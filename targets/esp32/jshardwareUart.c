/*
 * This file is designed to support FREERTOS functions in Espruino,
 * a JavaScript interpreter for Microcontrollers designed by Gordon Williams
 *
 * Copyright (C) 2016 by Juergen Marsch
 *
 * This Source Code Form is subject to the terms of the Mozilla Publici
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * This file is designed to be parsed during the build process
 *
 * Contains ESP32 board specific functions.
 * ----------------------------------------------------------------------------
 */

#include "jshardwareUart.h"
#include "driver/uart.h"
#include <stdio.h>
#include <string.h>
#include "jsdevices.h"
#include "jsinteractive.h"

#define uart_Serial1 0
#define uart_Serial2 1
#define uart_Serial3 2

// Driver deletion invalidates objects on which uart_read_bytes may be waiting.
// Coordinate setup/unsetup in the Espruino task with polling in the UART task.
static volatile bool uartTaskRunning;
static volatile bool uartTaskPauseRequested;
static volatile bool uartTaskPaused;

#ifdef BLUETOOTH
#include "BLE/esp32_gatts_func.h"
#endif

#ifdef ESPR_USE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include <unistd.h>
#endif

void jshSetDeviceInitialised(IOEventFlags device, bool isInit);

void initUart(int uart_num, uart_config_t uart_config, int txpin, int rxpin){
  esp_err_t err;

  err = uart_param_config(uart_num, &uart_config);
  ESP_ERROR_CHECK(err);
  err = uart_set_pin(uart_num, txpin, rxpin, -1, -1);
  ESP_ERROR_CHECK(err);
  // ESP-IDF requires a nonzero TX buffer to be larger than the 128-byte
  // hardware FIFO. Keep this reduced from the former 1024 bytes, but valid.
  err = uart_driver_install(uart_num, 512, 256, 0, NULL, 0);
  ESP_ERROR_CHECK(err);
}

static void uninitSerialUnlocked(IOEventFlags device) {
  if(device == EV_SERIAL1) {
    if (jshIsDeviceInitialised(EV_SERIAL1))
      uart_driver_delete(uart_Serial1);
    jshSetDeviceInitialised(EV_SERIAL1, false);
  } else if(device == EV_SERIAL2){
    if (jshIsDeviceInitialised(EV_SERIAL2))
      uart_driver_delete(uart_Serial2);
    jshSetDeviceInitialised(EV_SERIAL2, false);
#if ESPR_USART_COUNT>2
  } else if(device == EV_SERIAL3){
    if (jshIsDeviceInitialised(EV_SERIAL3))
      uart_driver_delete(uart_Serial3);
    jshSetDeviceInitialised(EV_SERIAL3, false);
#endif
  }
}

static void pauseUartTask() {
  uartTaskPauseRequested = true;
  while (uartTaskRunning && !uartTaskPaused)
    vTaskDelay(1);
}

static void resumeUartTask() {
  uartTaskPauseRequested = false;
}

void uninitSerial(IOEventFlags device) {
  pauseUartTask();
  uninitSerialUnlocked(device);
  resumeUartTask();
}

void initSerial(IOEventFlags device, JshUSARTInfo *inf){
  uart_config_t uart_config = {
    .baud_rate = inf->baudRate,
    .data_bits = (inf->bytesize == 7) ? UART_DATA_7_BITS : UART_DATA_8_BITS,
    .stop_bits = (inf->stopbits == 1) ? UART_STOP_BITS_1 : UART_STOP_BITS_2,
    .parity = UART_PARITY_DISABLE,
    .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    .rx_flow_ctrl_thresh = 122,
  };
  switch(inf->parity){
    case 0: uart_config.parity = UART_PARITY_DISABLE; break;
    case 1: uart_config.parity = UART_PARITY_ODD; break;
    case 2: uart_config.parity = UART_PARITY_EVEN; break;
  }
  pauseUartTask();
  uninitSerialUnlocked(device);
  int pinTX = (inf->pinTX == 0xFF) ? -1 : pinInfo[inf->pinTX].pin;
  int pinRX = (inf->pinRX == 0xFF) ? -1 : pinInfo[inf->pinRX].pin;
  if(device == EV_SERIAL1) {
    initUart(uart_Serial1, uart_config, -1, -1); // FIXME: pins?
    jshSetFlowControlEnabled(device, inf->xOnXOff, inf->pinCTS);
    jshSetDeviceInitialised(EV_SERIAL1, true);
  } else if(device == EV_SERIAL2){
    if(pinTX<0) pinTX = 4; // FIXME: use what's in jspininfo
    if(pinRX<0) pinRX = 5;
    initUart(uart_Serial2, uart_config, pinTX, pinRX);
    jshSetFlowControlEnabled(device, inf->xOnXOff, inf->pinCTS);
    jshSetDeviceInitialised(EV_SERIAL2, true);
#if ESPR_USART_COUNT>2
  } else if(device == EV_SERIAL3){
    if(pinTX<0) pinTX = 17; // FIXME: use what's in jspininfo
    if(pinRX<0) pinRX = 16;
    initUart(uart_Serial3, uart_config, pinTX, pinRX);
    jshSetFlowControlEnabled(device, inf->xOnXOff, inf->pinCTS);
    jshSetDeviceInitialised(EV_SERIAL3, true);
#endif
  }
  resumeUartTask();
}



void initConsole() {
  bool needUART = true;
#ifdef ESPR_USE_USB_SERIAL_JTAG
  /* Configure USB-CDC driver */
  usb_serial_jtag_driver_config_t usb_serial_config = {
    .tx_buffer_size = 256,
    .rx_buffer_size = 512
  };
  if (!usb_serial_jtag_is_driver_installed()) {
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb_serial_config));
  }
  jshSetDeviceInitialised(EV_USBSERIAL, true); // No need for USB flow control - backpressure is fine
  vTaskDelay(pdMS_TO_TICKS(1000)); // Now wait one second to allow USB to init if it's going to

  bool usbConnected = usb_serial_jtag_is_connected();
  if (usbConnected) {
    needUART = false;
  } else {
    usb_serial_jtag_driver_uninstall();
  }
#endif
#ifdef USB
  // if default console is USB serial, we're not going to Serial1 so don't enable it
  if (DEFAULT_CONSOLE_DEVICE == EV_USBSERIAL)
    needUART = false;
#endif

  if (needUART) {
    uart_config_t uart_config = {
      .baud_rate = 115200,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .rx_flow_ctrl_thresh = 122,
    };
    initUart(uart_Serial1, uart_config, -1, -1);
    // Don't use hardware flow control on most ESP32 boards. CTS is not connected on most boards, so XON/XOFF is best
    jshSetFlowControlEnabled(EV_SERIAL1, true, PIN_UNDEFINED);
    jshSetDeviceInitialised(EV_SERIAL1, true);
  }
  vTaskDelay(pdMS_TO_TICKS(50)); // wait a bit for the UART to settle
  jsiOneSecondAfterStartup(); // now push to the correct UART
}



void writeSerial(IOEventFlags device, uint8_t *buf, int len){
  int err;
#ifdef ESPR_USE_USB_SERIAL_JTAG
  if(device == EV_USBSERIAL && usb_serial_jtag_is_driver_installed()) {
    usb_serial_jtag_write_bytes(buf, len, pdMS_TO_TICKS(100)); // could return <0 for an error.
/* The USB CDC UART on the C3 only writes the data to USB after a newline.
    We don't want that, so we call flush in this uart task if any data has been sent. */
    usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(10));

  }
#endif
  if(device == EV_SERIAL1 && jshIsDeviceInitialised(EV_SERIAL1)){
    uart_write_bytes(uart_Serial1, buf, len);
  }
  if(device == EV_SERIAL2 && jshIsDeviceInitialised(EV_SERIAL2)){
    uart_write_bytes(uart_Serial2, buf, len);
  }
#if ESPR_USART_COUNT>2
  else if(device == EV_SERIAL3 && jshIsDeviceInitialised(EV_SERIAL3)){
    uart_write_bytes(uart_Serial3, buf, len);
  }
#endif
}

void pollSerialDevices() {
  uartTaskRunning = true;
  if (uartTaskPauseRequested) {
    uartTaskPaused = true;
    while (uartTaskPauseRequested)
      vTaskDelay(1);
    uartTaskPaused = false;
    return;
  }
  uint8_t buf[IOEVENT_MAX_LEN];
  bool busy = false;
  static uint16_t idleCount = 0;
#ifdef ESPR_USE_USB_SERIAL_JTAG
#endif
  // Handle transmission
  IOEventFlags device = jshGetDeviceToTransmit();
  bool hadBluetooth = false;
  while(device != EV_NONE) {
    busy = true;
    idleCount = 0;
    buf[0] = jshGetCharToTransmit(device); // get top device (FIXME: can this be cleaner?)
    int len = 1;

    switch(device){
  #ifdef BLUETOOTH
      case EV_BLUETOOTH: // FIXME: can we put multiple chars into buf and so reduce TX calls?
        gatts_sendNUSNotification(buf[0]);
        hadBluetooth = true;
        break;
  #endif
      default:
        while (jshGetDeviceToTransmit() == device && len<sizeof(buf))
          buf[len++] = jshGetCharToTransmit(device);
        writeSerial(device, buf, len);
        break;
    }
    device = jshGetDeviceToTransmit();
  }
  #ifdef BLUETOOTH
  if (hadBluetooth) gatts_sendNUSNotificationIfNotEmpty();
  #endif
  // Handle Receive
  if (jshGetIOCharEventsFree() < 256) { // if we don't have enough space for data
    jshHadEvent(); // ensure we wake up the main task
    vTaskDelay(pdMS_TO_TICKS(10)); // wait for the espruino task
    return; // don't bother reading if we can't put the data in
  }
  // sleep handling - if idle for 5s, we start waiting 100ms for data - otherwise just 1ms
  TickType_t ticksToWait = (idleCount>5000) ? pdMS_TO_TICKS(100) : pdMS_TO_TICKS(5);
  if (busy) ticksToWait=0; // if sending data, don't wait to receive
  int len;
  /* FIXME: we should use esp_vfs_usb_serial_jtag_use_driver/esp_vfs_dev_uart_register
  and then 'select' on ALL of these open files - then we can sleep for however long
  we want. */
#ifdef ESPR_USE_USB_SERIAL_JTAG
  if (usb_serial_jtag_is_connected()) {
    len = usb_serial_jtag_read_bytes(buf, sizeof(buf), ticksToWait);
    ticksToWait = 0;
    if(len > 0) {
      jshPushIOCharEvents(EV_USBSERIAL, buf, len);
      busy = true;
    }
  }
#endif
  if(jshIsDeviceInitialised(EV_SERIAL1)){
    len = uart_read_bytes(uart_Serial1, buf, sizeof(buf), ticksToWait);
    ticksToWait = 0;
    if(len > 0) {
      jshPushIOCharEvents(EV_SERIAL1, buf, len);
      busy = true;
    }
  }
  if(jshIsDeviceInitialised(EV_SERIAL2)){
    len = uart_read_bytes(uart_Serial2, buf, sizeof(buf), ticksToWait);
    ticksToWait = 0;
    if(len > 0) {
      jshPushIOCharEvents(EV_SERIAL2, buf, len);
      busy = true;
    }
  }
#if ESPR_USART_COUNT>2
  if(jshIsDeviceInitialised(EV_SERIAL3)){
    len = uart_read_bytes(uart_Serial3, buf, sizeof(buf), ticksToWait);
    ticksToWait = 0;
    if(len > 0) {
      jshPushIOCharEvents(EV_SERIAL3, buf, len);
      busy = true;
    }
  }
#endif
  // if nothing else needs IO (no USB, no serial active) ensure we sleep to give other tasks a go!
  if (ticksToWait)
    vTaskDelay(pdMS_TO_TICKS(500));
  // idle counter
  if (busy) idleCount = 0;
  else if (idleCount<65535) idleCount++;
}
