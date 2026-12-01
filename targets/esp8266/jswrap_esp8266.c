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

// Because the ESP8266 JS wrapper is assured to be running on an ESP8266 we
// can assume that inclusion of ESP8266 headers will be acceptable.
#include <c_types.h>
#include <user_interface.h>
#include <mem.h>
#include "osapi_release.h"
#include <ping.h>
#include <espconn.h>
#include <espmissingincludes.h>
#include <uart.h>

#define _GCC_WRAP_STDINT_H
typedef long long int64_t;

#include <jswrap_esp8266.h>
#include <network_esp8266.h>
#include "jsinteractive.h" // Pull in the jsiConsolePrint function
#include <log.h>
#include <jswrap_neopixel.h>


/*JSON{
  "type": "class",
  "class" : "ESP8266",
  "ifdef" : "ESP8266"
}
Class containing utility functions for the
[ESP8266](https://www.espruino.com/EspruinoESP8266)
*/

// ESP8266.reboot

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "reboot",
  "generate" : "jswrap_ESP8266_reboot"
}
Perform a hardware reset/reboot of the esp8266.

```
require("ESP8266").reboot();
```
*/
void jswrap_ESP8266_reboot() {
  jshReboot();
}

//===== ESP8266.getResetInfo

/**
 * Retrieve the reset information that is stored when the ESP8266 resets.
 * The result will be a JS object containing the details.
 */
/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "getResetInfo",
  "generate" : "jswrap_ESP8266_getResetInfo",
  "return"   : ["JsVar","An object with the reset cause information"]
}
At boot time the esp8266's firmware captures the cause of the reset/reboot. This
function returns this information in an object with the following fields:

* `reason`: "power on", "wdt reset", "exception", "soft wdt", "restart", "deep
  sleep", or "reset pin"
* `exccause`: exception cause
* `epc1`, `epc2`, `epc3`: instruction pointers
* `excvaddr`: address being accessed
* `depc`: (?)

```
print("Last reset:", require("ESP8266").getResetInfo().reason); // eg. "power on"
```
*/
JsVar *jswrap_ESP8266_getResetInfo() {
  struct rst_info* info = system_get_rst_info();
  JsVar *restartInfo = jsvNewObject();
  extern char *rst_codes[]; // in user_main.c

  jsvObjectSetStringChild(restartInfo, "reason", rst_codes[info->reason]);
  jsvObjectSetIntChild(restartInfo, "exccause", info->exccause);
  jsvObjectSetIntChild(restartInfo, "epc1", info->epc1);
  jsvObjectSetIntChild(restartInfo, "epc2", info->epc2);
  jsvObjectSetIntChild(restartInfo, "epc3", info->epc3);
  jsvObjectSetIntChild(restartInfo, "excvaddr", info->excvaddr);
  jsvObjectSetIntChild(restartInfo, "depc", info->depc);
  return restartInfo;
}

//===== ESP8266.logDebug

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "logDebug",
  "generate" : "jswrap_ESP8266_logDebug",
  "params"   : [
    ["enable", "bool", "Enable or disable the debug logging."]
  ]
}
Enable or disable the logging of debug information. A value of `true` enables
debug logging while a value of `false` disables debug logging. Debug output is
sent to UART1 (gpio2).
 */
void jswrap_ESP8266_logDebug(bool enable) {
  os_printf("ESP8266.logDebug, enable=%d\n", enable);
  esp8266_logInit(enable ? LOG_MODE_ON1 : LOG_MODE_OFF);
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "setLog",
  "generate" : "jswrap_ESP8266_setLog",
  "params"   : [
    ["mode", "int", "Debug log mode: 0=off, 1=in-memory only, 2=in-mem and uart0, 3=in-mem and uart1."]
  ]
}
Set the debug logging mode. It can be disabled (which frees ~1.2KB of heap),
enabled in-memory only, or in-memory and output to a UART.

```
var esp = require("ESP8266");
esp.setLog(1); // log to memory only
esp.printLog(); // print the log
```
 */
void jswrap_ESP8266_setLog(int mode) {
  os_printf("ESP8266 setLog, mode=%d\n", mode);
  esp8266_logInit(mode);
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "printLog",
  "generate" : "jswrap_ESP8266_printLog"
}
Prints the contents of the debug log to the console.

```
require("ESP8266").printLog();
```
 */
void jswrap_ESP8266_printLog() {
  JsVar *line = esp8266_logGetLine();
  while (!jsvIsEmptyString(line)) {
    jsiConsolePrintStringVar(line);
    jsvUnLock(line);
    line = esp8266_logGetLine();
  }
  jsvUnLock(line);
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "readLog",
  "generate" : "esp8266_logGetLine",
  "returns"  : "String with one line from the log, up to 128 characters long"
}
Returns one line from the log or up to 128 characters.

```
var line = require("ESP8266").readLog();
```
 */

//===== ESP8266.dumpSocketInfo

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "dumpSocketInfo",
  "generate" : "jswrap_ESP8266_dumpSocketInfo"
}
Dumps info about all sockets to the log. This is for troubleshooting the socket
implementation.
 */
void jswrap_ESP8266_dumpSocketInfo(void) {
  esp8266_dumpAllSocketData();
}

//===== ESP8266.setCPUFreq

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "setCPUFreq",
  "generate" : "jswrap_ESP8266_setCPUFreq",
  "params"   : [
    ["freq", "JsVar", "Desired frequency - either 80 or 160."]
  ]
}
**Note:** This is deprecated. Use `E.setClock(80/160)` **Note:** Set the
operating frequency of the ESP8266 processor. The default is 160Mhz.

**Warning**: changing the cpu frequency affects the timing of some I/O
operations, notably of software SPI and I2C, so things may be a bit slower at
80Mhz.

*/
void jswrap_ESP8266_setCPUFreq(
    JsVar *jsFreq //!< Operating frequency of the processor.  Either 80 or 160.
  ) {
  jshSetSystemClock(jsFreq);
}

//===== ESP8266.getState

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "getState",
  "generate" : "jswrap_ESP8266_getState",
  "return"   : ["JsVar", "The state of the ESP8266"]
}
Returns an object that contains details about the state of the ESP8266 with the
following fields:

* `sdkVersion` - Version of the SDK.
* `cpuFrequency` - CPU operating frequency in MHz.
* `freeHeap` - Amount of free heap in bytes.
* `maxCon` - Maximum number of concurrent connections.
* `flashMap` - Configured flash size&map: '512KB:256/256' .. `'4MB:512/512'`
* `flashKB` - Configured flash size in KB as integer
* `flashChip` - Type of flash chip as string with manufacturer & chip, ex: `'0xEF 0x4016'`

```
var s = require("ESP8266").getState();
print("Free heap", s.freeHeap, "bytes, CPU", s.cpuFrequency, "MHz");
```
*/
JsVar *jswrap_ESP8266_getState() {
  // Create a new variable and populate it with the properties of the ESP8266 that we
  // wish to return.
  JsVar *esp8266State = jsvNewObject();
  jsvObjectSetStringChild(esp8266State, "sdkVersion", system_get_sdk_version());
  jsvObjectSetIntChild(esp8266State, "cpuFrequency", system_get_cpu_freq());
  jsvObjectSetIntChild(esp8266State, "freeHeap", system_get_free_heap_size());
  jsvObjectSetIntChild(esp8266State, "maxCon", espconn_tcp_get_max_con());

  uint32_t map = system_get_flash_size_map();
  extern char *flash_maps[]; // in user_main.c
  extern uint16_t flash_kb[]; // in user_main.c
  extern char *flash_maps_alt[]; // in user_main.c

  jsvObjectSetStringChild(esp8266State, "flashMap",
    ( map == 2  && flash_kb[map] == 1024  && ESP_COMBINED_SIZE >= 1024 ) ? flash_maps_alt[map] : flash_maps[map] );

  jsvObjectSetIntChild(esp8266State, "flashKB", flash_kb[map]);

  uint32_t fid = spi_flash_get_id();
  uint32_t chip = (fid&0xff00)|((fid>>16)&0xff);
  char buff[16];
  os_sprintf(buff, "0x%02lx 0x%04lx", (long unsigned int) (fid & 0xff), (long unsigned int) chip);
  jsvObjectSetStringChild(esp8266State, "flashChip", buff);

  return esp8266State;
}

//===== ESP8266.getFreeFlash

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "getFreeFlash",
  "generate" : "jswrap_ESP8266_getFreeFlash",
  "return"   : ["JsVar", "Array of objects with `addr` and `length` properties describing the free flash areas available"]
}
**Note:** This is deprecated. Use `require("Flash").getFree()`
*/
JsVar *jswrap_ESP8266_getFreeFlash() {
  return jshFlashGetFree();
}

//===== ESP8266.crc32


/* This is the basic CRC-32 calculation with some optimization but no
 * table lookup. The the byte reversal is avoided by shifting the crc reg
 * right instead of left and by using a reversed 32-bit word to represent
 * the polynomial.
 * From: http://www.hackersdelight.org/hdcodetxt/crc.c.txt
 */
uint32_t crc32(uint8_t *buf, uint32_t len) {
  uint32_t crc = 0xFFFFFFFF;
  while (len--) {
    uint8_t byte = *buf++;
    crc = crc ^ byte;
    for (int8_t j=7; j>=0; j--) {
      uint32_t mask = -(crc & 1);
      crc = (crc >> 1) ^ (0xEDB88320 & mask);
    }
  }
  return ~crc;
}

/*JSON{
 "type"     : "staticmethod",
 "class"    : "ESP8266",
  "ifdef"   : "ESP8266",
 "name"     : "crc32",
 "generate" : "jswrap_ESP8266_crc32",
 "return"   : ["JsVar", "32-bit CRC"],
 "params"   : [
   ["arrayOfData", "JsVar", "Array of data to CRC"]
 ]
}
```
require("ESP8266").crc32([1,2,3])
```
*/
JsVar *jswrap_ESP8266_crc32(JsVar *jsData) {
  if (!jsvIsArray(jsData)) {
    jsExceptionHere(JSET_ERROR, "Data must be an array");
    return NULL;
  }
  JSV_GET_AS_CHAR_ARRAY(data, len, jsData);
  uint32_t crc = data ? crc32((uint8_t*)data, len) : 0;
  return jsvNewFromInteger(crc);
}

//===== ESP8266.neopixelWrite

// Good article on timing requirements:
// http://wp.josh.com/2014/05/13/ws2812-neo­pixels-are-not-so-finicky-once-you-get-t­o-know-them/
// Summary:
// zero: high 350ns, max 500ns; low 600ns, max 5us
// one : high 700ns, min 500ns; low 600ns, max 5us
// latch: low min 6us

/*JSON{
 "type"     : "staticmethod",
 "class"    : "ESP8266",
  "ifdef"   : "ESP8266",
 "name"     : "neopixelWrite",
 "generate" : "jswrap_ESP8266_neopixelWrite",
 "params"   : [
   ["pin", "pin", "Pin for output signal."],
   ["arrayOfData", "JsVar", "Array of LED data."]
 ]
}

**This function is deprecated.** Please use `require("neopixel").write(pin,
data)` instead
*/
void jswrap_ESP8266_neopixelWrite(Pin pin, JsVar *jsArrayOfData) {
  jswrap_neopixel_write(pin, jsArrayOfData);
}

//===== ESP8266.deepSleep
/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP8266",
  "ifdef"    : "ESP8266",
  "name"     : "deepSleep",
  "generate" : "jswrap_ESP8266_deepSleep",
  "params"   : [
    ["micros", "JsVar", "Number of microseconds to sleep."],
    ["option", "JsVar", "possible values are 0, 1, 2 or 4"]
  ]
}
Put the ESP8266 into 'deep sleep' for the given number of microseconds, reducing
power consumption drastically.

meaning of option values:

0 - the 108th Byte of init parameter decides whether RF calibration will be
performed or not.

1 - run RF calibration after waking up. Power consumption is high.

2 - no RF calibration after waking up. Power consumption is low.

4 - no RF after waking up. Power consumption is the lowest.

**Note:** unlike normal Espruino boards' 'deep sleep' mode, ESP8266 deep sleep
actually turns off the processor. After the given number of microseconds have
elapsed, the ESP8266 will restart as if power had been turned off and then back
on. *All contents of RAM will be lost*. Connect GPIO 16 to RST to enable wakeup.

**Special:** 0 microseconds cause sleep forever until external wakeup RST pull
down occurs.

```
require("ESP8266").deepSleep(10000000, 2); // sleep for 10 seconds (GPIO16 must be connected to RST)
```
*/
void   jswrap_ESP8266_deepSleep(JsVar *jsMicros, JsVar *jsOption) {
  if (!jsvIsInt(jsMicros)) {
    jsExceptionHere(JSET_ERROR, "Invalid microseconds");
    return;
  }

  uint8_t option = jsvGetInteger(jsOption);
  system_deep_sleep_set_option(option);

  uint64_t sleepTime = jsvGetLongInteger(jsMicros);
  system_deep_sleep(sleepTime);
}

