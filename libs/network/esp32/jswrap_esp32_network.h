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
 * Contains ESP32 and Wifi library specific functions.
 *
 * FOR DESCRIPTIONS OF THE WIFI FUNCTIONS IN THIS FILE, SEE
 * libs/network/jswrap_wifi.c (or https://www.espruino.com/Reference#Wifi)
 * ----------------------------------------------------------------------------
 */

#include "jswrap_wifi.h"

void jswrap_ESP32_ping(
    JsVar *ipAddr,      //!< A string or integer representation of an IP address.
    JsVar *pingCallback //!< Optional callback function.
);

void esp32_wifi_init();
void jswrap_esp32_wifi_soft_init();

const char *wifiReasonToString(int r);
/// Called from the event loop (via jsnet_exec_pending) when a scan has completed (WIFI_EVENT_SCAN_DONE)
void esp32_wifi_scan_done();
/// Called from the event loop (via jsnet_exec_pending): if we don't seem to be connected to anything, stop wifi
void stopWifiIfIdle();
/**
 * Invoke the JavaScript callback to notify the program that an ESP8266
 * WiFi event has occurred.
 */
void sendWifiEvent(
    const char *eventName, //!< The ESP32 WiFi event type.
    JsVar *jsDetails  //!< The JS object to be passed as a parameter to the callback.
);