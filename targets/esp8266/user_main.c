/*
 * This file is part of Espruino, a JavaScript interpreter for Microcontrollers
 *
 * Copyright (C) 2015 Gordon Williams <gw@pur3.co.uk>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * This file is designed to be parsed during the build process
 *
 * Contains ESP8266 board specific functions.
 * ----------------------------------------------------------------------------
 */

#include <user_interface.h>
#include "osapi_release.h"
#include <sntp.h>
#include <uart.h>
#include <espmissingincludes.h>

#define _GCC_WRAP_STDINT_H
typedef long long int64_t;

#include <jsdevices.h>
#include <jsinteractive.h>
#include <jswrap_esp8266_network.h>
#include <jswrap_esp8266.h>
#include "jswrapper.h"
#include <log.h>
#include "ESP8266_board.h"

// --- Constants
// The size of the task queue
#define TASK_QUEUE_LENGTH 10

// Should we introduce a ticker to say we are still alive?
#define EPS8266_BOARD_HEARTBEAT

// --- Forward definitions
static void mainLoop();

// --- File local variables

// The task queue for the app
static os_event_t taskAppQueue[TASK_QUEUE_LENGTH];

// Flag indicating whether or not main loop processing is suspended.
static bool suspendMainLoopFlag = false;

// Time structure for main loop time suspension.
static os_timer_t mainLoopSuspendTimer;

// --- Globals

uint16_t espFlashKB; // KB of flash (512, 1024, 2048, 4096)

// --- Functions

#if 0
/**
 * A callback function to be invoked when a line has been entered on the telnet client.
 * Here we want to pass that line to the JS parser for processing.
 */
static void telnetLineCB(char *line) {
  jsiConsolePrintf("LineCB: %s", line);
  // Pass the line to the interactive module ...

  jshPushIOCharEvents(jsiGetConsoleDevice(), line, strlen(line));
  //jspEvaluate(line, false);
  //jsiDumpState();
  telnet_send("JS> ");
} // End of lineCB


/**
 * When we have been allocated a TCP/IP address, this function is called back.  Obviously
 * there is little we can do at the network level until we have an IP.
 */
static void gotIpCallback() {
  telnet_startListening(telnetLineCB);
} // End of gotIpCallback
#endif

char *rst_codes[] = { // used in jswrap_ESP8266_network.c
  "power on", "wdt reset", "exception", "soft wdt", "restart", "deep sleep", "reset pin",
};
char *flash_maps[] = { // used in jswrap_ESP8266_network.c
  "512KB:256/256", "256KB", "1MB:512/512", "2MB:512/512", "4MB:512/512",
  "2MB:1024/1024", "4MB:1024/1024"
};
char *flash_maps_alt[] = { // used in jswrap_ESP8266_network.c
  "512KB:256/256", "256KB", "1MB:1024", "2MB:1024", "4MB:512/512",
  "2MB:1024/1024", "4MB:1024/1024"
};
uint16_t flash_kb[] = { // used in jswrap_ESP8266_network.c
  512, 256, 1024, 2048, 4096, 2048, 4096,
};

/**
 * Dump the ESP8266 restart information.
 * This is purely for debugging.
 * When an ESP8266 crashes, before it ends, it records its exception information.
 * This function retrieves that data and logs it.
 */
static void dumpRestart() {
  struct rst_info *rstInfo = system_get_rst_info();
  os_printf("Restart info:\n");
  os_printf("  reason:   %d=%s\n", rstInfo->reason, rst_codes[rstInfo->reason]);
  os_printf("  exccause: %x\n", rstInfo->exccause);
  os_printf("  epc1:     %x\n", rstInfo->epc1);
  os_printf("  epc2:     %x\n", rstInfo->epc2);
  os_printf("  epc3:     %x\n", rstInfo->epc3);
  os_printf("  excvaddr: %x\n", rstInfo->excvaddr);
  os_printf("  depc:     %x\n", rstInfo->depc);
}

/**
 * Banner printed at boot-up below the big Espruino banner
 */
void jshPrintBanner() {
  uint32_t fid = spi_flash_get_id();
  uint32_t chip = (fid&0xff00)|((fid>>16)&0xff);
  uint32_t map = system_get_flash_size_map();
  os_printf("Espruino "JS_VERSION"\nFlash map %s, manuf 0x%lx chip 0x%lx\n",
      flash_maps[map], (long unsigned int) (fid & 0xff), (long unsigned int)chip);
  jsiConsolePrintf(
    "Flash map %s, manuf 0x%x chip 0x%x\n",
    (( map == 2  && flash_kb[map] == 1024  && ESP_COMBINED_SIZE >= 1024) ? flash_maps_alt[map] : flash_maps[map]),
    fid & 0xff, chip);
  if ((chip == 0x4013 && map != 0) || (chip == 0x4016 && map != 4 && map != 6)) {
    jsiConsolePrint("WARNING: *** Your flash chip does not match your flash map ***\n");
  }
}

/**
 * Queue a task for the main loop.
 */
static void queueTaskMainLoop() {
  system_os_post(TASK_APP_QUEUE, TASK_APP_MAINLOOP, 0);
}


/**
 * Suspend processing the main loop for a period of time.
 */
void suspendMainLoop(
    uint32 interval //!< suspension interval in milliseconds
  ) {
  suspendMainLoopFlag = true;
  os_timer_arm(&mainLoopSuspendTimer, interval, 0 /* No repeat */);
}


/**
 * Enable main loop processing.
 */
static void enableMainLoop() {
  suspendMainLoopFlag = false;
  queueTaskMainLoop();
}

/**
 * Idle callback from the SDK, triggers an idle loop iteration
 */
static void idle(void) {
  // The idle callback comes form the SDK's ets_run function just before it puts the
  // processor to sleep waiting for an interrupt to occur. I.e. it's really a
  // "I am about to idle the processor" interrupt not a persistent "I am idle"
  // callback that comes over and over.
  // We thus have to use this callback to trigger something so it doesn't in fact go
  // idle.
  system_os_post(TASK_APP_QUEUE, TASK_APP_MAINLOOP, 0);
}


/**
 * The event handler for ESP8266 tasks as created by system_os_post() on the TASK_APP_QUEUE.
 */
static void eventHandler(
    os_event_t *pEvent //!<
  ) {

  switch (pEvent->sig) {
  // Handle the main loop event.
  case TASK_APP_MAINLOOP:
    mainLoop();
    break;
  // Handle the event to process received data.
  case TASK_APP_RX_DATA:
    {
    // Get the data from the UART RX buffer.  If the size of the returned data is
    // not zero, then push it onto the Espruino processing queue for characters.
      char pBuffer[100];
      int size = getRXBuffer(pBuffer, sizeof(pBuffer));
      if (size > 0) {
        jshPushIOCharEvents(EV_SERIAL1, pBuffer, size);
      }
    }
    break;
  // Handle the unknown event type.
  default:
    os_printf("user_main: eventHandler: Unknown task type: %ld", (long int) pEvent->sig);
    break;
  }
}


static uint32 lastTime = 0;

/**
 * Perform the main loop processing.
 * This is where work is performed
 * as often as possible.
 */
static void mainLoop() {
  if (suspendMainLoopFlag == true) {
    return;
  }
  jsiLoop();

#ifdef EPS8266_BOARD_HEARTBEAT
  if (system_get_time() - lastTime > 1000 * 1000 * 60) {
    lastTime = system_get_time();
    // system_get_free_heap_size adds a newline !?
    char *t = sntp_get_real_time((uint32)(jshGetSystemTime()/1000000));
    int l = strlen(t);
    if (l > 2) t[l-1] = 0;
    os_printf("%s, heap: %u\n", t, system_get_free_heap_size());
  }
#endif

  // Setup for another callback
  queueTaskMainLoop();
}


/**
 * The ESP8266 provides a mechanism to register a callback that is invoked when initialization
 * of the ESP8266 is complete.  This is the implementation of that callback.  At this point
 * we can assume that the ESP8266 is fully ready to do work for us.
 */
static void initDone() {
  os_printf("> initDone\n");

#ifndef NO_FOTA
  #include <ota.h>
  otaInit(88);
#endif

#ifdef DEBUG
   extern void gdbstub_init();
   gdbstub_init();
#ifdef ESPR_EXCEPTION_HANDLER
   esp8266_exception_handler_init(); // gdbstub replaced it, chain to gdbstub
#endif
#endif

  // Discard any junk data in the input as this is a boot.
  //uart_rx_discard();

  jshInit(); // Initialize the hardware
  jswHWInit();
  jsvInit(JSVAR_CACHE_SIZE); // Initialize the variables
  jsiInit(true); // Initialize the interactive subsystem
  // note: the wifi gets hooked-up via wifi_soft_init called from jsiInit

  // Register the event handlers.
  system_os_task(eventHandler, TASK_APP_QUEUE, taskAppQueue, TASK_QUEUE_LENGTH);

  // At this point, our JavaScript environment should be up and running.

  jswrap_wifi_restore();

#ifdef RELEASE
  jswrap_ESP8266_logDebug(false);
#endif

  // Register the idle callback handler to run the main loop
  //ets_set_idle_cb(idle_cb, NULL); //
  queueTaskMainLoop(); // get things going without idle callback

  os_printf("< initDone\n");
  return;
}

/**
 * Initialize the UART
 */
void user_uart_init() {
  int defaultBaudRate = 9600;
#ifdef DEFAULT_CONSOLE_BAUDRATE
  defaultBaudRate = DEFAULT_CONSOLE_BAUDRATE;
#endif

  uart_init(defaultBaudRate, 115200); // keep debug uart at fixed baud rate

  os_delay_us(1000); // make sure there's a gap on uart output
  //UART_SetPrintPort(1);
  esp8266_logInit(LOG_MODE_ON1);
}

/**
 * This is a required function needed for ESP8266 SDK.  It allows RF parameters, in particular
 * whether to calibrate the RF, to be set before the SDK does the calibration, which happens
 * before user_init() is called.
 */
void user_rf_pre_init() {
  system_update_cpu_freq(CLOCK_SPEED_MHZ);
// RF calibration: 0=do what byte 114 of esp_init_data_default says, 1=calibrate VDD33 and TX
  // power (18ms); 2=calibrate VDD33 only (2ms); 3=full calibration (200ms). The default value of
  // byte 114 is 0, which has the same effect as option 2 here. We're using option 3 'cause it's
  // unlikely anyone will notice the 200ms or the extra power consumption given that Espruino
  // doesn't really support low power sleep modes.
  // See the appending of the 2A-ESP8266_IOT_SDK_User_Manual.pdf
  system_phy_set_powerup_option(3); // 3: full RF calibration on reset (200ms)
  system_phy_set_max_tpw(82);       // 82: max TX power
  //os_printf("Time sys=%u rtc=%u\n", system_get_time(), system_get_rtc_time());
}

/**
 * user_rf_cal_sector_set is a required function that is called by the SDK to get a flash
 * sector number where it can store RF calibration data. This was introduced with SDK 1.5.4.1
 *
 * sector map for last 5 sectors for flash: ABCCC
 *   A : rf cal
 *   B : rf init data
 *   C : sdk parameters
*/
#ifdef ESPR_RODATA_IN_FLASH
#ifndef ESPR_EXCEPTION_HANDLER
#error "ESPR_RODATA_IN_FLASH needs ESPR_EXCEPTION_HANDLER"
#endif
// no lookup table for this switch: it runs before user_init(), before ESPR_EXCEPTION_HANDLER is installed,
// and const data is in flash, so a 16 bit read from a table would crash (LoadStoreError)
__attribute__((optimize("no-tree-switch-conversion")))
#endif
uint32 user_rf_cal_sector_set(void) {
  uint32_t rf_cal_sec = 0;
  switch (system_get_flash_size_map()) {
    case FLASH_SIZE_4M_MAP_256_256:
      rf_cal_sec = 128 - 5;
      break;
    case FLASH_SIZE_8M_MAP_512_512:
      rf_cal_sec = 256 - 5;
      break;
    case FLASH_SIZE_16M_MAP_512_512:
    case FLASH_SIZE_16M_MAP_1024_1024:
        rf_cal_sec = 512 - 5;
        break;
    case FLASH_SIZE_32M_MAP_512_512:
    case FLASH_SIZE_32M_MAP_1024_1024:
      rf_cal_sec = 1024 - 5;
      break;

    default:
      rf_cal_sec = 0;
      break;
  }
  return rf_cal_sec;
}

#ifdef ESPR_EXCEPTION_HANDLER
/* LoadStoreError (EXCCAUSE 3) is raised for 8/16 bit loads from IRAM or
 * memory-mapped flash (0x40000000..0x402FFFFF). Instead of skipping the
 * instruction we emulate L8UI/L16UI/L16SI with an aligned 32 bit read and
 * resume after it, so the interrupted code gets the correct value.
 * Everything else (stores, loads into a0/a1, other opcodes) is passed to
 * the previously registered handler, i.e. the SDK's fatal exception
 * handler, so behaviour stays as before for real bugs.
 * Runs in exception context: no JsVars, no printf, must live in IRAM. */
/* ROM function, returns the previously registered C handler. Declared here,
 * not in espmissingincludes.h, as gdbstub.c declares it with another type. */
extern EsprExcHandler _xtos_set_exception_handler(int cause, EsprExcHandler handler);
static EsprExcHandler esp8266_prev_lse_handler;
#ifdef DEBUG
static volatile uint32_t esp8266_lse_count;     // number of emulated loads
static volatile uint32_t esp8266_lse_pc;        // PC of last emulated load
static volatile uint32_t esp8266_lse_addr;      // address of last emulated load
static uint32_t esp8266_lse_reported;           // count already reported
#endif

static void __attribute__((section(".iram1.text")))
esp8266_load_store_handler(EsprExcFrame *frame, int cause) {
  uint32_t pc = frame->epc;
  uint32_t vaddr;
  __asm__ volatile ("rsr %0, excvaddr" : "=r"(vaddr));

  /* fetch the 3 instruction bytes using aligned 32 bit reads only */
  uint32_t base = pc & ~3u;
  uint32_t shift = (pc & 3) * 8;
  uint32_t w0 = *(volatile uint32_t *)base;
  uint32_t insn = w0;
  if (shift) {
    uint32_t w1 = *(volatile uint32_t *)(base + 4);
    insn = (w0 >> shift) | (w1 << (32 - shift));
  }
  uint32_t op0 = insn & 0xF;          // 2 = LSAI group
  uint32_t t   = (insn >> 4) & 0xF;   // target register
  uint32_t r   = (insn >> 12) & 0xF;  // 0=L8UI 1=L16UI 9=L16SI

  if (op0 != 2 || t < 2 || !(r == 0 || r == 1 || r == 9)) {
    esp8266_prev_lse_handler(frame, cause);  // not ours: old behaviour
    return;
  }

  uint32_t val = *(volatile uint32_t *)(vaddr & ~3u) >> ((vaddr & 3) * 8);
  if (r == 0) {
    val &= 0xFF;                                   // L8UI
  } else if (r == 1) {
    val &= 0xFFFF;                                 // L16UI
  } else {
    val = (uint32_t)(((int32_t)(val << 16)) >> 16); // L16SI, sign extend
  }
  frame->a2_15[t - 2] = val;
  frame->epc = pc + 3;                 // L8UI/L16UI/L16SI are always 3 bytes

#ifdef DEBUG
  esp8266_lse_count++;
  esp8266_lse_pc = pc;
  esp8266_lse_addr = vaddr;
#endif
}

/* May be called again (after gdbstub_init()), so never chain to ourselves */
void esp8266_exception_handler_init(void) {
  EsprExcHandler prev = _xtos_set_exception_handler(
      EXCCAUSE_LOAD_STORE_ERROR, esp8266_load_store_handler);
  if (prev != esp8266_load_store_handler) esp8266_prev_lse_handler = prev;
}

#ifdef DEBUG
/* Called from jshIdle(): report emulated loads outside exception context */
void esp8266_exception_handler_idle(void) {
  uint32_t count = esp8266_lse_count;
  if (count != esp8266_lse_reported) {
    esp8266_lse_reported = count;
    jsWarn("ESP8266: emulated narrow flash/IRAM read (count %d, PC 0x%x, addr 0x%x)",
           (int)count, (int)esp8266_lse_pc, (int)esp8266_lse_addr);
  }
}
#endif // DEBUG
#endif // ESPR_EXCEPTION_HANDLER

/**
 * The main entry point in an ESP8266 application.
 * It is where the logic of ESP8266 starts.
 */
void user_init() {
#ifdef ESPR_EXCEPTION_HANDLER
  // EXCCAUSE_UNALIGNED (9) is not handled: unaligned 32 bit accesses are bugs
  esp8266_exception_handler_init();
#endif
  system_timer_reinit(); // use microsecond os_timer_*

  user_uart_init();
  os_printf("\n\n\n*** Espruino esp8266 booting\n\n");
  //uart0_sendStr("\n\n\n\n*** ESP8266 ***\n");
  os_delay_us(1000);

  // Dump the restart exception information.
  dumpRestart();
  os_printf("Heap: %d\n", system_get_free_heap_size());
  os_printf("Variables: %d @%dea = %dbytes\n", JSVAR_CACHE_SIZE, sizeof(JsVar),
      JSVAR_CACHE_SIZE * sizeof(JsVar));
  os_printf("Time sys=%u rtc=%u\n", system_get_time(), system_get_rtc_time());

  espFlashKB = flash_kb[system_get_flash_size_map()];

  // Time to initialize Wifi so it comes up the way we want it
  jswrap_ESP8266_wifi_init1();

  // Register the ESP8266 initialization callback.
  system_init_done_cb(initDone);

  os_timer_setfn(&mainLoopSuspendTimer, enableMainLoop, NULL);
}
