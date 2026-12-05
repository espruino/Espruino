/*
 * This file is part of Espruino, a JavaScript interpreter for Microcontrollers
 *
 * Copyright (C) 2013 Gordon Williams <gw@pur3.co.uk>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * ESP32 specific exposed components.
 * ----------------------------------------------------------------------------
 */
#include <stdio.h>

#include "jswrap_esp32.h"
#include "jshardwareAnalog.h"
#include "jsutils.h"
#include "jsinteractive.h"
#include "jsparse.h"
#include "jsflash.h"

#include "esp_system.h"
#include "esp_sleep.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_private/esp_clk.h"


#ifdef ESPR_USE_USB_SERIAL_JTAG
#include "hal/usb_serial_jtag_ll.h"
#include "driver/usb_serial_jtag.h"
#include "jshardwareUart.h"
#endif

#ifdef BLUETOOTH
#include "BLE/esp32_bluetooth_utils.h"
#endif
#include "jshardwareESP32.h"
#include "jshardwareSpi.h"


#ifndef ESP_ERR_SLEEP_REJECT
#define ESP_ERR_SLEEP_REJECT ESP_ERR_INVALID_STATE
#endif
#ifndef ESP_ERR_SLEEP_TOO_SHORT_SLEEP_DURATION
#define ESP_ERR_SLEEP_TOO_SHORT_SLEEP_DURATION ESP_ERR_INVALID_ARG
#endif

/*JSON{
  "type": "class",
  "class" : "ESP32",
  "ifdef" : "ESP32"
}
Class containing utility functions for the
[ESP32](https://www.espruino.com/ESP32)
*/

/*JSON{
 "type"     : "staticmethod",
 "class"    : "ESP32",
 "ifdef" : "ESP32",
 "name"     : "setAtten",
 "generate" : "jswrap_ESP32_setAtten",
 "params"   : [
   ["pin", "pin", "Pin for Analog read"],
   ["atten", "int", "Attenuate factor"]]
}
Valid atten values are:
* 0 - measurable input voltage range is 100 mV ~ 950 mV (ADC_ATTEN_DB_0).
* 1 - measurable input voltage range is 100 mV ~ 1250 mV (ADC_ATTEN_DB_2_5).
* 2 - measurable input voltage range is 150 mV ~ 1750 mV (ADC_ATTEN_DB_6).
* 3 - measurable input voltage range is 150 mV ~ 2450 mV (ADC_ATTEN_DB_12).

```
ESP32.setAtten(D34, 3); // measure up to ~2.45v on D34
print(analogRead(D34));
```
*/
void jswrap_ESP32_setAtten(Pin pin,int atten){
  if (!jshIsPinValid(pin)) {
    jsExceptionHere(JSET_ERROR, "Invalid pin");
    return;
  }
  if (atten < 0 || atten > 3) {
    jsExceptionHere(JSET_ERROR, "Invalid atten value. Must be 0-3");
    return;
  }
  rangeADC(pin, atten);
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "reboot",
  "generate" : "jswrap_ESP32_reboot"
}
Perform a hardware reset/reboot of the ESP32.

```
ESP32.reboot(); // hardware reset
```
*/
void jswrap_ESP32_reboot() {
  jshReboot();
} // End of jswrap_ESP32_reboot

static bool esp32IsValidDeepSleepWakeupPin(Pin pin) {
  gpio_num_t gpio = pinToESP32Pin(pin);
  if (gpio < 0 || gpio >= GPIO_NUM_MAX) return false;
  return esp_sleep_is_valid_wakeup_gpio(gpio);
}

static uint64_t esp32DeepSleepGpioMask(Pin pin) {
  return 1ULL << pinToESP32Pin(pin);
}

void _jswrap_ESP32_deepSleep_ext0(Pin pin, int level) {
  if (!esp32IsValidDeepSleepWakeupPin(pin)) {
    jsExceptionHere(JSET_ERROR, "EXT0: Invalid pin");
    return;
  }
#ifdef CONFIG_IDF_TARGET_ESP32C3
  esp_deep_sleep_enable_gpio_wakeup(esp32DeepSleepGpioMask(pin), level);
#else
  esp_sleep_enable_ext0_wakeup(pinToESP32Pin(pin), level);
#endif
}

void _jswrap_ESP32_deepSleep_ext1(JsVar *pinVar, JsVarInt mode) {
  uint64_t pinSum = 0;
  if (jsvIsArray(pinVar)) {
    JsvIterator it;
    jsvIteratorNew(&it, pinVar, JSIF_DEFINED_ARRAY_ElEMENTS);
    while (jsvIteratorHasElement(&it)) {
      Pin pin = jshGetPinFromVarAndUnLock(jsvIteratorGetValue(&it));
      if (!esp32IsValidDeepSleepWakeupPin(pin)) {
        jsvIteratorFree(&it);
        jsExceptionHere(JSET_ERROR, "EXT1: Invalid pin");
        return;
      }
      pinSum |= esp32DeepSleepGpioMask(pin);

      jsvIteratorNext(&it);
    }
    jsvIteratorFree(&it);
  } else {
    // We really expected an array of pins but
    // handle case of a single pin anyway
    Pin pin = jshGetPinFromVar(pinVar);
    if (!esp32IsValidDeepSleepWakeupPin(pin)) {
      jsExceptionHere(JSET_ERROR, "Invalid pin");
      return;
    }
    pinSum = esp32DeepSleepGpioMask(pin);
  }

  if ((mode < 0) || (mode > 1)) {
    jsExceptionHere(JSET_ERROR, "Invalid mode (%d)!", mode);
    return;
  }

#ifdef CONFIG_IDF_TARGET_ESP32C3
  esp_deep_sleep_enable_gpio_wakeup(pinSum, mode);
#else
  esp_sleep_enable_ext1_wakeup(pinSum, mode);
#endif
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "deepSleep",
  "generate" : "jswrap_ESP32_deepSleep",
  "params"   : [ ["us", "JsVar", "Sleep time in us, or an object (see below)"] ]
}
Put device in deepsleep state for "us" microseconds. This is the lowest
power sleep state. When it wakes, it reboots as if powered on again -
the contents of RAM is lost.

In 2v30 and later `us` can also be an object with the following fields:

```
{
  timeout : int,    // timeout to wake IN MILLISECONDS
  ext0 : pin,       // pin to wake on ext0
  ext0Level : bool, // pin level to wake on - default=true (high)
  ext1 : pin | [pin,pin,pin,...],  // pin(s) to wake on ext1
  ext1Level : bool, // pin level to wake on - default=true
                    // true = at least one pin high to wake
                    // false = all pins must be low to wake
}
```

On ESP32-C3, valid wakeup pins are GPIO 0–5 (e.g. `D3` for the power button).
On other ESP32 variants, pins must be [RTC GPIOs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/gpio.html#gpio-summary).

On 2v29 and earlier firmware `us` was 32 bits, so delays of much over 35 minutes would roll over and not wake the device. This is now fixed.
*/
void jswrap_ESP32_deepSleep(JsVar *us) {
  if (jsvIsObject(us)) {
    JsVar *v;
    v = jsvObjectGetChildIfExists(us, "timeout");
    if (v) esp_sleep_enable_timer_wakeup((uint64_t)(jsvGetLongInteger(v)*1000));
    jsvUnLock(v);
    v = jsvObjectGetChildIfExists(us, "ext0");
    if (jsvIsPin(v)) {
      _jswrap_ESP32_deepSleep_ext0(jshGetPinFromVar(v), jsvObjectGetIntegerChildOr(us, "ext0Level", 1)!=0);
    } else if (v) jsExceptionExpecting(JSET_TYPEERROR, "Pin", v);
    jsvUnLock(v);
    v = jsvObjectGetChildIfExists(us, "ext1");
    if (jsvIsPin(v) || jsvIsArray(v)) {
      _jswrap_ESP32_deepSleep_ext1(v, jsvObjectGetIntegerChildOr(us, "ext1Level", 1));
    } else if (v) jsExceptionExpecting(JSET_TYPEERROR, "Pin or Array", v);
    jsvUnLock(v);
  } else {
    esp_sleep_enable_timer_wakeup((uint64_t)jsvGetLongInteger(us));
  }
  esp_deep_sleep_start(); // This function does not return.
} // End of jswrap_ESP32_deepSleep

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "deepSleepExt0",
  "generate" : "jswrap_ESP32_deepSleep_ext0",
  "params"   : [
    ["pin", "pin", "Pin to trigger wakeup"],
    ["level", "int", "Logic level to trigger"]
  ]
}
Put device in deepsleep state until interrupted by pin "pin".
On ESP32-C3, valid wakeup pins are GPIO 0–5 (e.g. `D3` for the power button).
On other ESP32 variants, pins must be [RTC GPIOs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/gpio.html#gpio-summary).

```
ESP32.deepSleepExt0(D0, 0); // sleep until D0 is pulled low (eg. a button)
```
*/
void jswrap_ESP32_deepSleep_ext0(Pin pin, int level) {
  _jswrap_ESP32_deepSleep_ext0(pin, level);
  esp_deep_sleep_start(); // This function does not return.
} // End of jswrap_ESP32_deepSleep_ext0

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "deepSleepExt1",
  "generate" : "jswrap_ESP32_deepSleep_ext1",
  "params"   : [
    ["pinVar", "JsVar", "Array of Pins to trigger wakeup"],
    ["mode", "int", "Trigger mode"]
  ]
}
Put device in deepsleep state until interrupted by pins in the "pinVar" array.
The trigger "mode" determines the pin state which will wake up the device.
Valid modes are:

* `0: ESP_EXT1_WAKEUP_ALL_LOW` - all nominated pins must be set LOW to trigger wakeup
* `1: ESP_EXT1_WAKEUP_ANY_HIGH` - any of nominated pins set HIGH will trigger wakeup

On ESP32-C3, valid wakeup pins are GPIO 0–5.
On other ESP32 variants, pins must be [RTC GPIOs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/gpio.html#gpio-summary).

```
ESP32.deepSleepExt1([D32, D33], 1); // sleep until D32 or D33 goes high
```
*/
void jswrap_ESP32_deepSleep_ext1(JsVar *pinVar, JsVarInt mode) {
  _jswrap_ESP32_deepSleep_ext1(pinVar, mode);
  esp_deep_sleep_start(); // This function does not return.
} // End of jswrap_ESP32_deepSleep_ext1

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "getWakeupCause",
  "generate" : "jswrap_ESP32_getWakeupCause",
  "return"   : ["int", "The cause of the ESP32's wakeup from sleep"]
}
Returns a variable identifying the cause of wakeup from deep sleep.
Possible causes include:

* `0: ESP_SLEEP_WAKEUP_UNDEFINED` - reset was not caused by exit from deep sleep
* `2: ESP_SLEEP_WAKEUP_EXT0` - Wakeup caused by external signal using RTC_IO
* `3: ESP_SLEEP_WAKEUP_EXT1` - Wakeup caused by external signal using RTC_CNTL
* `4: ESP_SLEEP_WAKEUP_TIMER` - Wakeup caused by timer
* `5: ESP_SLEEP_WAKEUP_TOUCHPAD` - Wakeup caused by touchpad
* `6: ESP_SLEEP_WAKEUP_ULP` - Wakeup caused by ULP program
* `7: ESP_SLEEP_WAKEUP_GPIO` - Wakeup caused by GPIO (light sleep only)
* `8: ESP_SLEEP_WAKEUP_UART` - Wakeup caused by UART (light sleep only)

```
if (ESP32.getWakeupCause() == 2) print("Woken by a pin (EXT0)");
```
*/
int jswrap_ESP32_getWakeupCause() {
  return esp_sleep_get_wakeup_cause();
} // End of jswrap_ESP32_getWakeupCause

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "getWakeupPin",
  "generate" : "jswrap_ESP32_getWakeupPin",
  "return"   : ["pin", "The Pin that caused the ESP32's wakeup from sleep, or undefined"]
}
Returns the pin responsible for the wakeup, or `undefined` if none.

```
var pin = ESP32.getWakeupPin();
if (pin) print("Woken up by", pin);
```
*/
Pin jswrap_ESP32_getWakeupPin() {
#ifdef CONFIG_IDF_TARGET_ESP32C3
  uint64_t wakeup_pin_mask = esp_sleep_get_gpio_wakeup_status();
  if (wakeup_pin_mask != 0) {
    return __builtin_ffsll(wakeup_pin_mask) - 1; // Calculate the GPIO number from the bitmask
  }
#else
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_EXT1) { // Returns a bitmask of pins that triggered EXT1 wakeup
    uint64_t wakeup_pin_mask = esp_sleep_get_ext1_wakeup_status();
    if (wakeup_pin_mask != 0) {
        return __builtin_ffsll(wakeup_pin_mask) - 1; // Calculate the GPIO number from the bitmask
    }
  }
#endif
  return PIN_UNDEFINED;
}

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef"    : "ESP32",
  "name"     : "lightSleep",
  "generate" : "jswrap_ESP32_lightSleep",
  "params"   : [ ["ms", "int", "Sleep time in milliseconds"] ]
}
Enter light sleep for approximately `ms` milliseconds, then resume execution
here. Unlike deep sleep, RAM and JS state are preserved.

On boards with USB Serial/JTAG console, the USB link drops during sleep;
reconnect the cable or reopen the serial port. Avoid tools that reset the
chip on connect (DTR toggle) if you need to verify RAM was preserved.

Stopping WiFi/BLE with `ESP32.enableWifi(false)` and `ESP32.enableBLE(false)`
before sleeping reduces power draw significantly.

```
print("Sleeping...");
ESP32.lightSleep(5000); // sleep for 5 seconds - JS state is kept
print("Awake again");
```
*/
void jswrap_ESP32_lightSleep(JsVarInt ms) {
  if (ms <= 0) return;

#ifdef ESPR_USE_USB_SERIAL_JTAG
  bool usbEnabled = usb_serial_jtag_is_driver_installed();
  // ConsoleTask (priority 20) outruns the Espruino task and keeps calling
  // usb_serial_jtag_read_bytes while USJ pads are gated in light sleep,
  // which can fault and reset the chip. Pause it for the sleep window.
  TaskHandle_t uartTaskHandle = xTaskGetHandle("uartTask");
  if (uartTaskHandle) vTaskSuspend(uartTaskHandle);
  vTaskDelay(1); // let ConsoleTask finish its current read slice
  if (usbEnabled) {
    usb_serial_jtag_ll_txfifo_flush();
    usb_serial_jtag_driver_uninstall();
  }
#endif

  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_err_t err = esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);
  // FIXME: what about wakeup with pins?? maybe this could be part of Espruino's 'setDeepSleep'?
  if (err != ESP_OK) {
#ifdef ESPR_USE_USB_SERIAL_JTAG
    if (usbEnabled) {
      usb_serial_jtag_driver_config_t usb_cfg = {.tx_buffer_size = 128, .rx_buffer_size = 128};
      usb_serial_jtag_driver_install(&usb_cfg);
      if (uartTaskHandle) vTaskResume(uartTaskHandle);
    }
#endif
    jsExceptionHere(JSET_ERROR, "lightSleep: %d", err);
    return;
  }

  err = esp_light_sleep_start();

  /* jsiIdle advances timers using (now - jsiLastIdleTime). While we blocked
   * here the clock jumped but jsiLastIdleTime did not — the next idle pass
   * would subtract the full sleep from every setInterval/setTimeout, often
   * re-firing them in a tight loop until the watchdog resets. */
  jsiLastIdleTime = jshGetSystemTime();

#ifdef ESPR_USE_USB_SERIAL_JTAG
  if (usbEnabled) {
    usb_serial_jtag_driver_config_t usb_cfg = {.tx_buffer_size = 128, .rx_buffer_size = 128};
    usb_serial_jtag_driver_install(&usb_cfg);
    if (uartTaskHandle) vTaskResume(uartTaskHandle);
  }
#endif

  if (err != ESP_OK &&
      err != ESP_ERR_SLEEP_TOO_SHORT_SLEEP_DURATION &&
      err != ESP_ERR_SLEEP_REJECT) {
    jsExceptionHere(JSET_ERROR, "lightSleep: %d", err);
  }
}


// prep defined on CONFIG_ESPTOOLPY_FLASHMODE_XX 
#if defined(CONFIG_ESPTOOLPY_FLASHMODE_QIO)
#define ESP32_FLASH_MODE "qio"
#elif defined(CONFIG_ESPTOOLPY_FLASHMODE_QOUT)
#define ESP32_FLASH_MODE "qout"
#elif defined(CONFIG_ESPTOOLPY_FLASHMODE_DIO)
#define ESP32_FLASH_MODE "dio"
#elif defined(CONFIG_ESPTOOLPY_FLASHMODE_DOUT)
#define ESP32_FLASH_MODE "dout"
#else
#define ESP32_FLASH_MODE "unknown"
#endif

/*JSON{
  "type"     : "staticmethod",
  "class"    : "ESP32",
  "ifdef" : "ESP32",
  "name"     : "getState",
  "generate" : "jswrap_ESP32_getState",
  "return"   : ["JsVar", "The state of the ESP32"]
}
Returns an object that contains details about the state of the ESP32 with the
following fields:

* `sdkVersion` - Version of the SDK.
* `freeHeap` - Amount of free heap in bytes.
* `BLE` - Status of BLE, enabled if true.
* `Wifi` - Status of Wifi, enabled if true.
* `minHeap` - Minimum heap, calculated by heap_caps_get_minimum_free_size
* `psramSize`- Total PSRAM Size (in Bytes)
* `model` - The SoC model name (e.g. esp32, esp32s3, esp32c3)
* `cores` - Number of CPU cores available on the silicon chip
* `revision` - Silicon revision version number
* `flashSize` - Total physical flash chip capacity in bytes
* `embeddedFlash` - True if flash memory is embedded within the SoC die
* `largestBlock` - Maximum block size that can be allocated (due to fragmentation)
* `flashMode` - SPI flash mode the firmware was built for (e.g. `qio`, `dio`)
* `flashFreq` - SPI flash frequency the firmware was built for (e.g. `80m`, `40m`)

```
var s = ESP32.getState();
print("Free heap", s.freeHeap, "bytes, SDK", s.sdkVersion);
```
*/
JsVar *jswrap_ESP32_getState() {
  // Create a new variable and populate it with the properties of the ESP32 that we
  // wish to return.
  esp_chip_info_t chip_info;
  esp_chip_info(&chip_info);

  uint32_t flash_size = 0;

  esp_err_t flash_err = esp_flash_get_size(NULL, &flash_size);
  if (flash_err != ESP_OK) {
    flash_size = 0;
  }

  bool is_emb_flash = (chip_info.features & CHIP_FEATURE_EMB_FLASH) != 0;

  size_t psram_size = 0;
  multi_heap_info_t psram_info;
  heap_caps_get_info(&psram_info, MALLOC_CAP_SPIRAM);
  psram_size = psram_info.total_free_bytes + psram_info.total_allocated_bytes;

  JsVar *esp32State = jsvNewObject();
  jsvObjectSetStringChild(esp32State, "sdkVersion", esp_get_idf_version());
  jsvObjectSetIntChild(esp32State, "freeHeap", esp_get_free_heap_size());
  jsvObjectSetBoolChild(esp32State, "BLE", ESP32_Get_NVS_Status(ESP_NETWORK_BLE));
  jsvObjectSetBoolChild(esp32State, "Wifi", ESP32_Get_NVS_Status(ESP_NETWORK_WIFI));
  jsvObjectSetIntChild(esp32State, "minHeap", (JsVarInt)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
  jsvObjectSetIntChild(esp32State, "psramSize", (JsVarInt)psram_size);
  jsvObjectSetStringChild(esp32State, "model", CONFIG_IDF_TARGET);
  jsvObjectSetIntChild(esp32State, "cores", chip_info.cores);
  jsvObjectSetIntChild(esp32State, "revision", chip_info.revision);
  jsvObjectSetIntChild(esp32State, "flashSize", flash_size);
  jsvObjectSetBoolChild(esp32State, "embeddedFlash", is_emb_flash);
  jsvObjectSetIntChild(esp32State, "largestBlock", heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  jsvObjectSetStringChild(esp32State, "flashMode", ESP32_FLASH_MODE);
  jsvObjectSetStringChild(esp32State, "flashFreq", CONFIG_ESPTOOLPY_FLASHFREQ);
  return esp32State;
} // End of jswrap_ESP32_getState

#ifdef BLUETOOTH
/*JSON{
 "type"     : "staticmethod",
 "class"    : "ESP32",
 "ifdef" : "ESP32",
 "name"     : "setBLE_Debug",
 "generate" : "jswrap_ESP32_setBLE_Debug",
 "params"   : [
   ["level", "int", "which events should be shown (GAP=1, GATTS=2, GATTC=4). Use 255 for everything"]
 ],
 "ifdef"  : "BLUETOOTH"
}
*/
void jswrap_ESP32_setBLE_Debug(int level){
  ESP32_setBLE_Debug(level);
}

/*JSON{
 "type"  : "staticmethod",
 "class"  : "ESP32",
 "ifdef" : "ESP32",
 "name"    : "enableBLE",
 "generate"  : "jswrap_ESP32_enableBLE",
 "params"  : [
   ["enable", "bool", "switches Bluetooth on or off" ]
 ],
 "ifdef"  : "BLUETOOTH"
}
Switches Bluetooth off/on, removes saved code from Flash, resets the board, and
on restart creates jsVars depending on available heap (actual additional 1800)

```
ESP32.enableBLE(false); // turn Bluetooth off for more memory (resets the board)
```
*/
void jswrap_ESP32_enableBLE(bool enable) { //may be later, we will support BLEenable(ALL/SERVER/CLIENT)
  ESP32_Set_NVS_Status(ESP_NETWORK_BLE,enable);
  jsfRemoveCodeFromFlash();
  esp_restart();
}
#endif
/*JSON{
 "type"  : "staticmethod",
 "class"  : "ESP32",
 "ifdef" : "ESP32",
 "name"    : "enableWifi",
 "generate"  : "jswrap_ESP32_enableWifi",
 "params"  : [
   ["enable", "bool", "switches Wifi on or off" ]
 ]
}
Switches Wifi off/on, removes saved code from Flash, resets the board, and on
restart creates jsVars depending on available heap (actual additional 3900)

```
ESP32.enableWifi(false); // turn WiFi off for more memory (resets the board)
```
*/
void jswrap_ESP32_enableWifi(bool enable) { //may be later, we will support BLEenable(ALL/SERVER/CLIENT)
  ESP32_Set_NVS_Status(ESP_NETWORK_WIFI,enable);
  jsfRemoveCodeFromFlash();
  esp_restart();
}

/*JSON{
 "type" : "staticmethod",
 "class"  : "ESP32",
 "ifdef" : "ESP32",
 "name"   : "setOTAValid",
 "generate" : "jswrap_ESP32_setOTAValid",
 "params" : [
   ["isValid", "bool", "Set whether this app is valid or not. If `isValid==false` the device will reboot." ]
 ]
}
This function is useful for ESP32 [OTA Updates](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/system/ota.html)

Normally Espruino is uploaded to the `factory` partition so this isn't so useful,
but it is possible to upload Espruino to the `ota_0` partition (or ota_1 if a different table has been added).

If this is the case, you can use this function to mark the currently running version of Espruino as good or bad.
 * If set as valid, Espruino will continue running, and the fact that everything is ok is written to flash
 * If set as invalid (false) Espruino will mark itself as not working properly and will reboot. The ESP32 bootloader
 will then start and will load any other partition it can find that is marked as ok.

```
ESP32.setOTAValid(true); // mark this OTA firmware as working
```
*/
void jswrap_ESP32_setOTAValid(bool isValid) {
  if (isValid) esp_ota_mark_app_valid_cancel_rollback();
  else esp_ota_mark_app_invalid_rollback_and_reboot();
}

