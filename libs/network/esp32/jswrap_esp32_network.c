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
 *
 * IMPORTANT: the functions in this file have tests in ./tests/wifi-test-mode.js
 * please maintain these tests if you make functional changes!
 * ----------------------------------------------------------------------------
 */

// Includes from ESP-IDF
#include "esp_wifi.h"
#include "esp_event_loop.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "mdns.h"
#include "ping/ping.h"
#include "ping/ping_sock.h"
#include "esp_ping.h"
#include "esp_sntp.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include "lwip/dns.h"
#include "jsinteractive.h"
#include "network.h"
#include "jswrap_modules.h"
#include "jswrap_esp32_network.h"
#include "jswrap_storage.h"

#include "jsutils.h"
#include "jshardware.h"

#define UNUSED(x) (void)(x)

static esp_event_handler_instance_t instance_wifi = NULL;
static esp_event_handler_instance_t instance_ip = NULL;

#ifndef TCPIP_ADAPTER_IF_STA
#define TCPIP_ADAPTER_IF_STA 0
#define TCPIP_ADAPTER_IF_AP  1
#endif

static void queueWifiCallbackAndUnLock(
  JsVar **g_jsCallback,  //!< Pointer to the global callback variable (will be set to NULL after call)
  JsVar *argument1,      //!< JsVar to pass as argument (will be freed)
  JsVar *argument2       //!< JsVar to pass as argument (will be freed)
);

// A callback function to be invoked on a disconnect response.
static JsVar *g_jsDisconnectCallback;

// A callback function to be invoked when we have an IP address.
static JsVar *g_jsGotIpCallback;

// A callback function to be invoked on ping responses.
static JsVar *g_jsPingCallback;

// A callback function to be invoked on gethostbyname responses.
static JsVar *g_jsHostByNameCallback;

// Ping settings. One ping session reports WIFI_PING_COUNT results through the single g_jsPingCallback.
#define WIFI_PING_COUNT       5    // pings per Wifi.ping() call
#define WIFI_PING_TIMEOUT_MS  1000 // ms until a ping counts as timed out
#define WIFI_PING_INTERVAL_MS 500  // ms between pings

// Is a Wifi.ping() still waiting for its results? Only touched on the interpreter task.
static bool g_pingActive = false;
static JsSysTime g_pingStartTime;

// A callback function to be invoked when we complete an access point scan.
static JsVar *g_jsScanCallback;

// A callback function to be invoked when we are being an access point.
static JsVar *g_jsAPStartedCallback;

// The last time we were connected/disconnected as a station.
static wifi_event_sta_connected_t g_lastEventStaConnected;
static wifi_event_sta_disconnected_t g_lastEventStaDisconnected;

// Are we connected as a station?
static bool g_isStaConnected = false;

// Has the station interface started?
static bool g_isStaStarted = false;

// Has the AP started?
static bool g_isAPStarted = false;

/// Number of retries when connecting
static int g_retryCounter = 0;

/// Should WIFI_EVENT_STA_START complete a pending Wifi.connect() request?
static bool g_connectAfterStaStart = false;

//===== Cross-task event queue
/* ESP-IDF calls us back from tasks other than the Espruino interpreter task:
 *  - WIFI_EVENT / IP_EVENT handlers run on the esp_event loop task
 *  - dns_gethostbyname callbacks run on the lwIP tcpip_thread
 *  - esp_ping callbacks run on the esp_ping task
 * Espruino's JsVar memory (and the g_js*Callback globals) may only be touched from the
 * interpreter task, so those callbacks must not use them. Instead they copy plain C data
 * into a WifiQueueMsg and post it with wifiQueuePost(). Like the Bluetooth stack does with
 * EV_BLUETOOTH_PENDING, the message is carried inside Espruino's own IO event queue: an EV_CUSTOM
 * event whose first bytes are EVC_WIFI | (WifiQueueType << EVC_DATA_SHIFT), followed by only
 * the union member that this message type uses. jswrap_esp32_wifi_eventHandler() unpacks it on
 * the interpreter task, where wifi_process_msg() does all the JsVar work. No separate FreeRTOS
 * queue and no idle handler are needed. */
typedef enum {
  WQ_STA_DISCONNECTED,
  WQ_STA_CONNECTED,
  WQ_GOT_IP,
#if CONFIG_LWIP_IPV6
  WQ_GOT_IP6,
#endif
  WQ_AP_STACONNECTED,
  WQ_AP_STADISCONNECTED,
  WQ_AP_START,
  WQ_AP_STOP,
  WQ_SCAN_DONE,
  WQ_DNS_RESULT,
  WQ_PING
} WifiQueueType;

typedef struct {
  WifiQueueType type;
  union {
    wifi_event_sta_disconnected_t staDisconnected;
    wifi_event_sta_connected_t staConnected;
    ip_event_got_ip_t gotIp;
#if CONFIG_LWIP_IPV6
    ip_event_got_ip6_t gotIp6;
#endif
    uint8_t mac[6];
    struct {
      wifi_ap_record_t *list; ///< malloc'd by the poster, freed by whoever consumes the message
      uint16_t count;
    } scan;
    struct {
      bool valid;
      ip_addr_t ip;
    } dns;
    struct {
      uint32_t transmitted, received, totalTimeMs, bytesReceived, elapsedMs;
    } ping;
  } u;
} WifiQueueMsg;

/// Bytes in front of the payload in each EV_CUSTOM event
#define WIFI_EVENT_HDR_LEN ((int)sizeof(IOCustomEventFlags))
/// Largest payload that fits into one Espruino IO event
#define WIFI_EVENT_MAX_PAYLOAD (IOEVENT_MAX_LEN - WIFI_EVENT_HDR_LEN)

/* Every payload must fit into one IO event, or it would be truncated. The struct sizes come from
 * ESP-IDF/lwIP and can change between IDF versions, so check them at compile time. */
#define WIFI_ASSERT_FITS(member) \
  _Static_assert(sizeof(((WifiQueueMsg*)0)->u.member) <= WIFI_EVENT_MAX_PAYLOAD, \
                 "Wifi event payload u." #member " does not fit in IOEVENT_MAX_LEN")
WIFI_ASSERT_FITS(staDisconnected);
WIFI_ASSERT_FITS(staConnected);
WIFI_ASSERT_FITS(gotIp);
#if CONFIG_LWIP_IPV6
WIFI_ASSERT_FITS(gotIp6);
#endif
WIFI_ASSERT_FITS(mac);
WIFI_ASSERT_FITS(scan);
WIFI_ASSERT_FITS(dns);
WIFI_ASSERT_FITS(ping);
_Static_assert(WQ_PING <= 0xFF, "WifiQueueType must fit in 8 bits");
_Static_assert(sizeof(IOCustomEventFlags) >= 2, "IOCustomEventFlags must hold EVC_WIFI and the WifiQueueType");

/// Set if a message had to be dropped because the IO event queue was full (reported from the event handler)
static volatile bool g_wifiQueueOverflow = false;
/// Sequence number for ping events (interpreter task only)
static uint8_t g_seq_no;

/// Number of payload bytes that a message of the given type carries
static int wifiPayloadSize(WifiQueueType type) {
  switch (type) {
  case WQ_STA_DISCONNECTED:   return sizeof(((WifiQueueMsg*)0)->u.staDisconnected);
  case WQ_STA_CONNECTED:      return sizeof(((WifiQueueMsg*)0)->u.staConnected);
  case WQ_GOT_IP:             return sizeof(((WifiQueueMsg*)0)->u.gotIp);
#if CONFIG_LWIP_IPV6
  case WQ_GOT_IP6:            return sizeof(((WifiQueueMsg*)0)->u.gotIp6);
#endif
  case WQ_AP_STACONNECTED:
  case WQ_AP_STADISCONNECTED: return sizeof(((WifiQueueMsg*)0)->u.mac);
  case WQ_SCAN_DONE:          return sizeof(((WifiQueueMsg*)0)->u.scan);
  case WQ_DNS_RESULT:         return sizeof(((WifiQueueMsg*)0)->u.dns);
  case WQ_PING:               return sizeof(((WifiQueueMsg*)0)->u.ping);
  case WQ_AP_START:
  case WQ_AP_STOP:
  default:                    return 0;
  }
}

/** Post a message to the interpreter task. Safe to call from any FreeRTOS task (not from an ISR).
 * Never touches JsVars. Returns false (and flags an overflow) if the message was dropped. */
static bool wifiQueuePost(const WifiQueueMsg *msg) {
  uint8_t buf[IOEVENT_MAX_LEN];
  IOCustomEventFlags flags = (IOCustomEventFlags)(EVC_WIFI | (msg->type << EVC_DATA_SHIFT));
  int len = wifiPayloadSize(msg->type);
  memcpy(buf, &flags, WIFI_EVENT_HDR_LEN);
  memcpy(&buf[WIFI_EVENT_HDR_LEN], &msg->u, len);
  // jshPushEvent also wakes the interpreter task (jshHadEvent)
  if (!jshPushEvent(EV_CUSTOM, buf, WIFI_EVENT_HDR_LEN + len)) {
    g_wifiQueueOverflow = true;
    return false;
  }
  return true;
}

#define EXPECT_CB_EXCEPTION(jsCB)   jsExceptionHere(JSET_ERROR, "Expecting callback function but got %v", jsCB)
#define EXPECT_OPT_EXCEPTION(jsOPT) jsExceptionHere(JSET_ERROR, "Expecting Object, got %t", jsOPT)

//===== mDNS
static bool mdns_started = 0;

void stopMDNS() {
  jsDebug(DBG_INFO, "Wifi:stopMDNS\n");
  if (mdns_started) {
    mdns_free();
    mdns_started = false;
  }
}

void startMDNS(const char *hostname) {
  jsDebug(DBG_INFO, "Wifi:startMDNS - %s\n", hostname);
  if (mdns_started) stopMDNS();
  esp_err_t err;
  err = mdns_init();
  if (err != ESP_OK) {
    jsDebug(DBG_ERROR, "mDNS init failed: %d\n", err);
    return;
  }
  err = mdns_hostname_set(hostname);
  if (err != ESP_OK) {
    jsDebug(DBG_ERROR, "mDNS hostname_set failed: %d\n", err);
    return;
  }
  err = mdns_service_add(NULL, "_telnet", "_tcp", 23, NULL, 0);
  if (err != ESP_OK) {
    jsDebug(DBG_ERROR, "mDNS service_add failed: %d\n", err);
    return;
  }
  mdns_started = true;
}

/// Convert an wifi_auth_mode_t data type to a string value.
static char *authModeToString(wifi_auth_mode_t authMode) {
  switch(authMode) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WEP: return "wep";
    case WIFI_AUTH_WPA_PSK: return "wpa";
    case WIFI_AUTH_WPA2_PSK: return "wpa2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "wpa_wpa2";
    case WIFI_AUTH_WPA3_PSK: return "wpa3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "wpa2_wpa3";
    default:  return "unknown";
  }
}

/// Convert an wifi_cipher_type_t data type to a string value.
static char *cipherTypeToString(wifi_cipher_type_t cipherType) {

  switch(cipherType) {
  case WIFI_CIPHER_TYPE_NONE: return "NONE";
  case WIFI_CIPHER_TYPE_WEP40: return "WEP40";
  case WIFI_CIPHER_TYPE_WEP104: return "WEP104";
  case WIFI_CIPHER_TYPE_TKIP: return "TKIP";
  case WIFI_CIPHER_TYPE_CCMP: return "CCMP";
  case WIFI_CIPHER_TYPE_TKIP_CCMP: return "TKIP+CCMP";
  }
  return "unknown";
}

/// Convert an wifi_second_chan_t data type to a string value.
static char *htModeToString(wifi_second_chan_t htMode) {
  switch(htMode) {
    case WIFI_SECOND_CHAN_NONE: return "HT20";
    case WIFI_SECOND_CHAN_ABOVE: return "HT40+";
    case WIFI_SECOND_CHAN_BELOW: return "HT40-";
    default: return "unknown";
  }
}

/// Convert a Wifi reason code to a string representation.
const char *wifiReasonToString(int r) {
  switch (r) {
    case 0: return "UNINITIALIZED"; // For wifi.getDetails().status
    case WIFI_REASON_UNSPECIFIED: return "UNSPECIFIED";
    case WIFI_REASON_AUTH_EXPIRE: return "AUTH_EXPIRE";
    case WIFI_REASON_AUTH_LEAVE: return "AUTH_LEAVE";
    case WIFI_REASON_ASSOC_EXPIRE: return "ASSOC_EXPIRE";
    case WIFI_REASON_ASSOC_TOOMANY: return "ASSOC_TOOMANY";
    case WIFI_REASON_NOT_AUTHED: return "NOT_AUTHED";
    case WIFI_REASON_NOT_ASSOCED: return "NOT_ASSOCED";
    case WIFI_REASON_ASSOC_LEAVE: return "ASSOC_LEAVE";
    case WIFI_REASON_ASSOC_NOT_AUTHED: return "ASSOC_NOT_AUTHED";
    case WIFI_REASON_DISASSOC_PWRCAP_BAD: return "DISASSOC_PWRCAP_BAD";
    case WIFI_REASON_DISASSOC_SUPCHAN_BAD: return "DISASSOC_SUPCHAN_BAD";
    case WIFI_REASON_IE_INVALID: return "IE_INVALID";
    case WIFI_REASON_MIC_FAILURE: return "MIC_FAILURE";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return "4WAY_HANDSHAKE_TIMEOUT";
    case WIFI_REASON_GROUP_KEY_UPDATE_TIMEOUT: return "GROUP_KEY_UPDATE_TIMEOUT";
    case WIFI_REASON_IE_IN_4WAY_DIFFERS: return "IE_IN_4WAY_DIFFERS";
    case WIFI_REASON_GROUP_CIPHER_INVALID: return "GROUP_CIPHER_INVALID";
    case WIFI_REASON_PAIRWISE_CIPHER_INVALID: return "PAIRWISE_CIPHER_INVALID";
    case WIFI_REASON_AKMP_INVALID: return "AKMP_INVALID";
    case WIFI_REASON_UNSUPP_RSN_IE_VERSION: return "UNSUPP_RSN_IE_VERSION";
    case WIFI_REASON_INVALID_RSN_IE_CAP: return "INVALID_RSN_IE_CAP";
    case WIFI_REASON_802_1X_AUTH_FAILED: return "802_1X_AUTH_FAILED";
    case WIFI_REASON_CIPHER_SUITE_REJECTED: return "CIPHER_SUITE_REJECTED";
    case WIFI_REASON_BEACON_TIMEOUT: return "BEACON_TIMEOUT";
    case WIFI_REASON_NO_AP_FOUND: return "NO_AP_FOUND";
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "HANDSHAKE_TIMEOUT";
    case WIFI_REASON_AUTH_FAIL: return "AUTH_FAIL";
    case WIFI_REASON_BSS_TRANSITION_DISASSOC: return "BSS_TRANSITION_DISASSOC";
    case WIFI_REASON_ASSOC_FAIL: return "ASSOC_FAIL";
    case WIFI_REASON_CONNECTION_FAIL: return "CONNECTION_FAIL";
    case WIFI_REASON_AP_TSF_RESET: return "AP_TSF_RESET";
    case WIFI_REASON_ROAMING: return "ROAMING";
    case WIFI_REASON_ASSOC_COMEBACK_TIME_TOO_LONG: return "ASSOC_COMEBACK_TIME_TOO_LONG";
    case WIFI_REASON_SA_QUERY_TIMEOUT: return "SA_QUERY_TIMEOUT";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: return "NO_AP_FOUND_W_COMPATIBLE_SECURITY";
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "NO_AP_FOUND_IN_AUTHMODE_THRESHOLD";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "NO_AP_FOUND_IN_RSSI_THRESHOLD";
    default: return "Unknown reason";
  }
}

/// Convert a wifi_mode_t data type to a string value.
static char *wifiModeToString(wifi_mode_t mode) {
  switch(mode) {
    case WIFI_MODE_NULL: return "NULL";
    case WIFI_MODE_STA: return "STA";
    case WIFI_MODE_AP: return "AP";
    case WIFI_MODE_APSTA: return "APSTA";
    default: return "UNKNOWN";
  }
}

/// Convert an wifi event to a string value.
const char *wifiEventToString(int e) {
  switch (e) {
    case WIFI_EVENT_STA_CONNECTED: return "STA_CONNECTED";
    case WIFI_EVENT_STA_DISCONNECTED: return "STA_DISCONNECTED";
    case WIFI_EVENT_STA_AUTHMODE_CHANGE: return "STA_AUTHMODE_CHANGE";
    case WIFI_EVENT_AP_STACONNECTED: return "AP_STACONNECTED";
    case WIFI_EVENT_AP_STADISCONNECTED: return "AP_STADISCONNECTED";
    case WIFI_EVENT_AP_PROBEREQRECVED: return "AP_PROBEREQRECVED";
    case WIFI_EVENT_WIFI_READY: return "WIFI_READY";
    case WIFI_EVENT_SCAN_DONE: return "SCAN_DONE";
    case WIFI_EVENT_STA_START: return "STA_START";
    case WIFI_EVENT_STA_STOP: return "STA_STOP";
    case WIFI_EVENT_STA_WPS_ER_SUCCESS: return "STA_WPS_ER_SUCCESS";
    case WIFI_EVENT_STA_WPS_ER_FAILED: return "STA_WPS_ER_FAILED";
    case WIFI_EVENT_STA_WPS_ER_TIMEOUT: return "STA_WPS_ER_TIMEOUT";
    case WIFI_EVENT_STA_WPS_ER_PIN: return "STA_WPS_ER_PIN";
    case WIFI_EVENT_AP_START: return "AP_START";
    case WIFI_EVENT_AP_STOP: return "AP_STOP";
    case WIFI_EVENT_MAX: return "MAX";
    case WIFI_EVENT_HOME_CHANNEL_CHANGE: return "HOME_CHANNEL_CHANGE";
    default: return "unknown";
  }
}

// Convert an IP address to a string. Returns 0 on failure
JsVar *ipToString(const ip_addr_t *ipAddr) {
  if (!ipAddr) return jsvNewNull();
  if (IP_IS_V4(ipAddr)) {
    const ip4_addr_t *ip4 = ip_2_ip4(ipAddr);
    return networkGetAddressAsString((uint8_t *)&ip4->addr, 4, 10, '.');
#if CONFIG_LWIP_IPV6
  } else if (IP_IS_V6(ipAddr)) {
    return jsvVarPrintf(IPV6STR,IPV62STR(ipAddr->u_addr.ip6));
  }
  return jsvVarPrintf("[UNKNOWN %d]", ipAddr->type);
#else
  }
  return jsvVarPrintf("[UNKNOWN]");
#endif

}
JsVar *espipToString(const esp_ip_addr_t *ipAddr) {
  assert(sizeof(ip_addr_t) == sizeof(esp_ip_addr_t)); // these are actually the same
  return ipToString((const ip_addr_t*)ipAddr);
}

// Convert a string to an IP address. Returns false on failure
bool stringToIP(ip_addr_t *ipAddr, const char *str) {
  if (!str) return false;
#if CONFIG_LWIP_IPV6
  const char *s = str;
  while (*s && *s!=':' && *s!='.') s++;
  char separator = *s;
  if (separator=='.') {
    ipAddr->type = IPADDR_TYPE_V4;
    ipAddr->u_addr.ip4.addr = networkParseIPv4Address(str);
    return true;
  } else if (separator==':') {
    ipAddr->type = IPADDR_TYPE_V6;
    // FIXME
    assert(0);
    return false;
  }
#else
  ((ip4_addr_t*)ipAddr)->addr = networkParseIPv4Address(str);
  return ((ip4_addr_t*)ipAddr)->addr!=0;
#endif
  return false;
}

/// convert WiFi error to a string value.
static char *wifiErrorToString(esp_err_t err){
  jsDebug(DBG_INFO, "wifiErrorToString %d: %s \n", err,esp_err_to_name(err));
  return (char *) esp_err_to_name(err);
}

/** Get the global object for the Wifi library/module, this is used in order to send the
 * "on event" callbacks to the handlers.
 */
static JsVar *getWifiModule() {
  JsVar *moduleName = jsvNewFromString("Wifi");
  JsVar *m = jswrap_require(moduleName);
  jsvUnLock(moduleName);
  return m;
}

/**
 * Invoke the JavaScript callback to notify the program that an ESP8266
 * WiFi event has occurred.
 */
static void sendWifiEvent(
    const char *eventName, //!< The ESP32 WiFi event type.
    JsVar *jsDetails  //!< The JS object to be passed as a parameter to the callback.
) {
  JsVar *module = getWifiModule();
  if (!module) {
    return; // out of memory?
  }

  // get event name as string and compose param list
  JsVar *params[1];
  params[0] = jsDetails;
  jsDebug(DBG_INFO, "sendWifiEvent %s\n", eventName);
  jsiQueueObjectCallbacks(module, eventName, params, 1);
  jsvUnLock(module);
  return;
}

/** Called when we can an AP or Station disconnect event. If
 * we don't seem to be connected to anything, stop wifi*/
void stopWifiIfIdle() {
  wifi_mode_t mode;
  esp_wifi_get_mode(&mode);
  if ((mode == WIFI_MODE_NULL ||
      (mode == WIFI_MODE_STA && !g_isStaConnected)) &&
      !g_jsScanCallback/*scanning*/) {
    jsDebug(DBG_INFO, "stopWifiIfIdle: calling esp_wifi_stop()\n");
    esp_wifi_stop();
  }
}

/** Hand the access points found by a scan to the JS callback.
 * Interpreter task only. Takes ownership of (and frees) list. */
static void wifi_process_scan_done(wifi_ap_record_t *list, uint16_t apCount) {
  /**
   * Create a JsVar that is an array of JS objects where each JS object represents a
   * retrieved access point set of information.   The structure of a record will be:
   * o authMode
   * o isHidden
   * o rssi
   * o channel
   * o ssid
   * When the array has been built, invoke the callback function passing in the array
   * of records.
   */
  if (g_jsScanCallback == NULL) {
    free(list);
    return;
  }
  JsVar *jsAccessPointArray = jsvNewArray(NULL, 0);
  for (int i=0; i<apCount; i++) {
    JsVar *jsCurrentAccessPoint = jsvNewObject();
    jsvObjectSetIntChild(jsCurrentAccessPoint, "rssi", list[i].rssi);
    jsvObjectSetStringChild(jsCurrentAccessPoint, "authMode", authModeToString(list[i].authmode));

    // The SSID may **NOT** be NULL terminated ... so handle that.
    char temp[sizeof(list[i].ssid) + 1] = {0}; // zero-fill array
    memcpy(temp, list[i].ssid, sizeof(list[i].ssid));
    jsvObjectSetStringChild(jsCurrentAccessPoint, "ssid", temp);
    sprintf(temp, MACSTR, MAC2STR(list[i].bssid));
    jsvObjectSetStringChild(jsCurrentAccessPoint, "mac", temp);
    sprintf(temp, "%d", list[i].primary);
    jsvObjectSetStringChild(jsCurrentAccessPoint, "channel", temp);
    // Detect hidden SSIDs (length 0 or first byte is empty)
    bool isHidden = (list[i].ssid[0] == '\0');
    jsvObjectSetBoolChild(jsCurrentAccessPoint, "isHidden", isHidden);
    jsvArrayPushAndUnLock(jsAccessPointArray, jsCurrentAccessPoint);
  }
  free(list);

  // We have now completed the scan callback, so now we can invoke the JS callback.
  JsVar *params[1] = { jsAccessPointArray };
  jsiQueueEvents(NULL, g_jsScanCallback, params, 1);

  jsvUnLock2(jsAccessPointArray, g_jsScanCallback);
  g_jsScanCallback = NULL;
}

/// Pass the result of a DNS lookup (ipAddr may be NULL on failure) to the JS callback. Interpreter task only.
static void wifi_dns_result_to_js(const ip_addr_t *ipAddr) {
  queueWifiCallbackAndUnLock(&g_jsHostByNameCallback, ipToString(ipAddr), NULL);
}

/** Is a ping session still delivering results? It is finished when the last result has been
 * handled. If that result never arrives (e.g. the event queue overflowed) the flag expires after
 * the time the session can take at most, so Wifi.ping() can't stay blocked for ever. */
static bool wifiPingInProgress() {
  if (!g_pingActive) return false;
  JsSysTime maxTime = jshGetTimeFromMilliseconds(
      WIFI_PING_COUNT * (WIFI_PING_TIMEOUT_MS + WIFI_PING_INTERVAL_MS) + 2000);
  if (jshGetSystemTime() - g_pingStartTime > maxTime) g_pingActive = false;
  return g_pingActive;
}

/// Build the JS ping response object and pass it to the ping callback. Interpreter task only.
static void wifi_process_ping(const WifiQueueMsg *msg) {
  jsDebug(DBG_INFO, "espruino_ping_event\n");

  uint32_t transmitted = msg->u.ping.transmitted;
  uint32_t received = msg->u.ping.received;
  // The last result of the session: a new Wifi.ping() is allowed from here on (also from the callback)
  if (transmitted >= WIFI_PING_COUNT) g_pingActive = false;
  if (g_jsPingCallback == NULL) return;

  JsVar *jsPingResponse = jsvNewObject();
  if (!jsPingResponse) return;

  jsvObjectSetIntChild(jsPingResponse, "totalCount", transmitted);
  jsvObjectSetIntChild(jsPingResponse, "totalBytes", received * msg->u.ping.bytesReceived);
  jsvObjectSetIntChild(jsPingResponse, "totalTime", msg->u.ping.totalTimeMs);
  jsvObjectSetIntChild(jsPingResponse, "respTime", msg->u.ping.elapsedMs);
  jsvObjectSetIntChild(jsPingResponse, "seqNo", ++g_seq_no);
  jsvObjectSetIntChild(jsPingResponse, "timeoutCount", (transmitted > received) ? (transmitted - received) : 0);
  jsvObjectSetIntChild(jsPingResponse, "bytes", msg->u.ping.bytesReceived);
  jsvObjectSetIntChild(jsPingResponse, "error", (transmitted > received) ? (transmitted - received) : 0);

  JsVar *params[1];
  params[0] = jsPingResponse;
  jsiQueueEvents(NULL, g_jsPingCallback, params, 1);
  jsvUnLock(jsPingResponse);
}

/** Handle one queued event. Runs on the interpreter task (from jswrap_esp32_wifi_eventHandler), so this is
 * where all the JsVar work happens. */
static void wifi_process_msg(const WifiQueueMsg *msg) {
  switch (msg->type) {
  case WQ_STA_DISCONNECTED: {
    const wifi_event_sta_disconnected_t *disconnected = &msg->u.staDisconnected;
    jsDebug(DBG_INFO, "Event: STA_DISCONNECTED\n");
    g_isStaConnected = false; // Flag as disconnected
    g_lastEventStaDisconnected = *disconnected; // Save the last disconnected info
    if (jsvIsFunction(g_jsDisconnectCallback)) {
      jsiQueueEvents(NULL, g_jsDisconnectCallback, NULL, 0);
      jsvUnLock(g_jsDisconnectCallback);
      g_jsDisconnectCallback = NULL;
    }
    JsVar *jsDetails = jsvNewObject();

    char temp[33];
    memcpy(temp, disconnected->ssid, 32);
    temp[32] = '\0';
    jsvObjectSetStringChild(jsDetails, "ssid", temp);
    sprintf(temp, MACSTR, MAC2STR(disconnected->bssid));
    jsvObjectSetStringChild(jsDetails, "mac", temp);
    sprintf(temp, "%d",disconnected->reason);
    jsvObjectSetStringChild(jsDetails, "reason", temp);
    jsvObjectSetStringChild(jsDetails, "msg", wifiReasonToString(disconnected->reason));
    sendWifiEvent("#ondisconnected", jsDetails);
    jsvUnLock(jsDetails);
    if (g_jsGotIpCallback) {
      /* If we were connecting, g_jsGotIpCallback is set. If we fail (eg this event is fired) then we
      should call the callback with the first argument as the error */
      queueWifiCallbackAndUnLock(&g_jsGotIpCallback, jsvNewFromString(wifiReasonToString(disconnected->reason)), NULL);
    }
    stopWifiIfIdle();
    break;
  }
  case WQ_STA_CONNECTED: {
    const wifi_event_sta_connected_t *connected = &msg->u.staConnected;
    g_isStaConnected = true; // Flag us as connected.
    g_lastEventStaConnected = *connected; // Save the last connected info
    // Publish the on("associated") event to any one who has registered an interest.
    JsVar *jsDetails = jsvNewObject();
    char temp[33];
    memcpy(temp, connected->ssid, 32);
    temp[32] = '\0';
    jsvObjectSetStringChild(jsDetails, "ssid", temp);
    sprintf(temp, MACSTR, MAC2STR(connected->bssid));
    jsvObjectSetStringChild(jsDetails, "mac", temp);
    sprintf(temp, "%d", connected->channel);
    jsvObjectSetStringChild(jsDetails, "channel", temp);
    sendWifiEvent("#onassociated", jsDetails);
    jsvUnLock(jsDetails);
    break;
  }
  case WQ_GOT_IP: {
    const ip_event_got_ip_t *ipevent = &msg->u.gotIp;
    JsVar *jsDetails = jsvNewObject();
    char temp[40]; // max: "xxx.xxx.xxx.xxx\0"
    sprintf(temp, IPSTR, IP2STR(&ipevent->ip_info.ip));
    jsvObjectSetStringChild(jsDetails, "ip", temp);
    sprintf(temp, IPSTR, IP2STR(&ipevent->ip_info.netmask));
    jsvObjectSetStringChild(jsDetails, "netmask", temp);
    sprintf(temp, IPSTR, IP2STR(&ipevent->ip_info.gw));
    jsvObjectSetStringChild(jsDetails, "gw", temp);
    jsDebug(DBG_INFO, "Wifi: About to emit connect!\n");
    sendWifiEvent("#onconnected", jsDetails);
    queueWifiCallbackAndUnLock(&g_jsGotIpCallback, jsvNewNull(), jsDetails);
    break;
  }
#if CONFIG_LWIP_IPV6
  case WQ_GOT_IP6: {
    esp_ip6_addr_t ip = msg->u.gotIp6.ip6_info.ip;
    JsVar *jsDetails = jsvNewObject();
    jsvObjectSetChildAndUnLock(jsDetails, "ip", jsvVarPrintf(IPV6STR,IPV62STR(ip)));
    jsvObjectSetBoolChild(jsDetails, "ipv6", true);
    jsDebug(DBG_INFO, "Wifi: About to emit connect!\n");
    sendWifiEvent("#onconnected", jsDetails);
    queueWifiCallbackAndUnLock(&g_jsGotIpCallback, jsvNewNull(), jsDetails);
    break;
  }
#endif
  case WQ_AP_STACONNECTED:
  case WQ_AP_STADISCONNECTED: {
    JsVar *jsDetails = jsvNewObject();
    char temp[18]; // "xx:xx:xx:xx:xx:xx\0"
    sprintf(temp, MACSTR, MAC2STR(msg->u.mac));
    jsvObjectSetStringChild(jsDetails, "mac", temp);
    sendWifiEvent(msg->type == WQ_AP_STACONNECTED ? "#onsta_joined" : "#onsta_left", jsDetails);
    jsvUnLock(jsDetails);
    break;
  }
  case WQ_AP_START: {
    // Called when we have started being an access point.
    g_isAPStarted = true;
    queueWifiCallbackAndUnLock(&g_jsAPStartedCallback, jsvNewNull(), NULL);
    // Wifi.on("ap_started", function() {...}): also fires when the AP is restarted by the system
    JsVar *jsDetails = jsvNewObject();
    sendWifiEvent("#onap_started", jsDetails);
    jsvUnLock(jsDetails);
    break;
  }
  case WQ_AP_STOP: {
    // Called when we have stopped being an access point.
    g_isAPStarted = false;
    // Wifi.on("ap_stopped", function() {...})
    JsVar *jsDetails = jsvNewObject();
    sendWifiEvent("#onap_stopped", jsDetails);
    jsvUnLock(jsDetails);
    stopWifiIfIdle();
    break;
  }
  case WQ_SCAN_DONE:
    /* Called when a previous network scan has completed.  Here we check to see if we have
      a registered callback that is interested in being called when a scan has completed
      and, if we do, we build the parameters for that callback and then invoke it.
      The access point list was already fetched from the driver by the event handler. */
    wifi_process_scan_done(msg->u.scan.list, msg->u.scan.count);
    stopWifiIfIdle();
    break;
  case WQ_DNS_RESULT:
    wifi_dns_result_to_js(msg->u.dns.valid ? &msg->u.dns.ip : NULL);
    break;
  case WQ_PING:
    wifi_process_ping(msg);
    break;
  }
}

/**
 * Wifi event handler
 * Here we get invoked whenever a WiFi event is received from the ESP32 WiFi subsystem.
 *
 * THIS RUNS ON THE esp_event LOOP TASK, NOT THE INTERPRETER TASK. It must not use any JsVar,
 * jsi* js* function or g_js*Callback variable. It does the plain-C work that has to happen right
 * away and posts a copy of the event with wifiQueuePost(); wifi_process_msg() does the JavaScript side. */
static void wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
  WifiQueueMsg msg;
  memset(&msg, 0, sizeof(msg));
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
    if (--g_retryCounter > 0 ) {
      esp_wifi_connect();
    } else {
      msg.type = WQ_STA_DISCONNECTED;
      msg.u.staDisconnected = *(wifi_event_sta_disconnected_t*)event_data;
      wifiQueuePost(&msg);
    }
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
    msg.type = WQ_STA_CONNECTED;
    msg.u.staConnected = *(wifi_event_sta_connected_t*)event_data;
    wifiQueuePost(&msg);
#if CONFIG_LWIP_IPV6
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_create_ip6_linklocal(netif); // IPv6 startup
#endif
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
    g_isStaStarted = true;
    // Complete a pending Wifi.connect() request after the station has started.
    if (g_connectAfterStaStart) {
      g_connectAfterStaStart = false;
      esp_err_t err = esp_wifi_connect();
      if (err != ESP_OK)
        jsDebug(DBG_INFO, "Wifi: event_handler STA_START: esp_wifi_connect: %d(%s)\n", err,wifiErrorToString(err));
    }
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_STOP) {
    g_isStaStarted = false;
  } else
  if (event_base == IP_EVENT && (event_id == IP_EVENT_STA_GOT_IP || event_id==IP_EVENT_GOT_IP6)) {
#if CONFIG_LWIP_IPV6
    if (event_id == IP_EVENT_GOT_IP6) {
      msg.type = WQ_GOT_IP6;
      msg.u.gotIp6 = *(ip_event_got_ip6_t*)event_data;
      wifiQueuePost(&msg);
      // DNS may not be set on some routers - default to Google IPv6
      ip_addr_t dns_v6;
      dns_v6.type = IPADDR_TYPE_V6;
      // 2001:4860:4860::8888 (Google IPv6 DNS)
      IP6_ADDR(&dns_v6.u_addr.ip6, 0x20014860, 0x48600000, 0x00000000, 0x00008888); //FIXME: is this the correct encoding, or is byte order wrong?
      dns_setserver(0, &dns_v6);
    } else
#endif
    if (event_id == IP_EVENT_STA_GOT_IP) {
      msg.type = WQ_GOT_IP;
      msg.u.gotIp = *(ip_event_got_ip_t*)event_data;
      wifiQueuePost(&msg);
    }
    // start mDNS (no JsVars involved)
    const char * hostname = NULL;
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_err_t err = esp_netif_get_hostname(netif, &hostname);
    if (err) hostname = NULL;
    if (hostname && hostname[0] != 0) {
      startMDNS(hostname);
    }
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
    msg.type = WQ_AP_STACONNECTED;
    memcpy(msg.u.mac, ((wifi_event_ap_staconnected_t*)event_data)->mac, sizeof(msg.u.mac));
    wifiQueuePost(&msg);
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
    msg.type = WQ_AP_STADISCONNECTED;
    memcpy(msg.u.mac, ((wifi_event_ap_stadisconnected_t*)event_data)->mac, sizeof(msg.u.mac));
    wifiQueuePost(&msg);
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_SCAN_DONE) {
    /* The scan results are only held by the driver until the next stop/scan, so fetch them here,
     * while we are sure they are still valid. Only g_jsScanCallback's pointer value is read, the
     * JsVar behind it is not touched. The list is handed to the interpreter task, which frees it. */
    msg.type = WQ_SCAN_DONE;
    if (g_jsScanCallback != NULL) {
      uint16_t apCount = 0;
      ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&apCount));
      if (apCount > 0) {
        wifi_ap_record_t *list = (wifi_ap_record_t *)malloc(sizeof(wifi_ap_record_t) * apCount);
        if (list) {
          ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&apCount, list));
          msg.u.scan.list = list;
          msg.u.scan.count = apCount;
        }
      }
    }
    if (!wifiQueuePost(&msg)) free(msg.u.scan.list);
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_START) {
    msg.type = WQ_AP_START;
    wifiQueuePost(&msg);
  } else
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STOP) {
    msg.type = WQ_AP_STOP;
    wifiQueuePost(&msg);
  }
}

/**
 * Initialize the one time ESP32 wifi components including the event
 * handler.
 */
void esp32_wifi_init() {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_ap();
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));

  ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &instance_wifi));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &instance_ip));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_GOT_IP6, &wifi_event_handler, NULL, &instance_ip));
  //ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, &wifi_event_handler, NULL, &instance_lost_ip));
  //ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, &wifi_event_handler, NULL, &instance_ap_ip));

  // Don't init wifi yet - wait until wifi.connect/startAP/setScan is called
}

/**
 * Some of the WiFi functions have a completion callback which is of the form:
 * function(err) { ... }
 * These callbacks are called with an error string (if an error is encountered) or null if there is
 * no error.  Since this occurrence happens a number of times, this helper function takes as input
 * a pointer to a callback function and a parameter.
 */
static void queueWifiCallbackAndUnLock(
  JsVar **g_jsCallback,  //!< Pointer to the global callback variable (will be set to NULL after call)
  JsVar *argument1,      //!< JsVar to pass as argument (will be freed)
  JsVar *argument2       //!< JsVar to pass as argument (will be freed)
) {
  jsDebug(DBG_INFO, "queueWifiCallbackAndUnLock\n");
  // Check that we have a callback function.
  if (!jsvIsFunction(*g_jsCallback)) {
    jsvUnLock2(argument1, argument2);
    return; // we have not got a function pointer: nothing to do
  }
  JsVar *params[2] = {argument1,argument2};
  jsiQueueEvents(NULL, *g_jsCallback, params, argument2?2:1);
  jsvUnLock3(argument1, argument2, *g_jsCallback); // unlock and delete the global callback
  *g_jsCallback = NULL;
}

/*JSON{
  "type":"init",
  "generate":"jswrap_esp32_wifi_soft_init"
}
*/

/**
 * Perform a soft initialization of ESP32 networking.
 */
void jswrap_esp32_wifi_soft_init() {
  jsDebug(DBG_INFO, "jswrap_esp32_wifi_soft_init()\n");
  JsNetwork net;
  networkCreate(&net, JSNETWORKTYPE_ESP32); // Set the network type to be ESP32
  networkState = NETWORKSTATE_ONLINE; // Set the global state of the networking to be online
}

/*JSON{
  "type":"kill",
  "generate":"jswrap_esp32_wifi_kill"
}
*/
/**
 * Release the JS callbacks that the Wifi library keeps locked in C globals. Without this they
 * survive a reset()/load(), keeping the old functions (and everything they close over) in
 * memory, and a late event could call a function from the previous program.
 */
void jswrap_esp32_wifi_kill() {
  /* Wifi events that are still in the IO event queue are processed after the reset. That is safe:
   * the callbacks below are cleared, so they only update the Wifi state flags, emit Wifi.on()
   * events and free any scan list. */
  g_wifiQueueOverflow = false;
  g_pingActive = false;
  JsVar **callbacks[] = {
    &g_jsDisconnectCallback, &g_jsGotIpCallback, &g_jsPingCallback,
    &g_jsHostByNameCallback, &g_jsScanCallback, &g_jsAPStartedCallback
  };
  for (unsigned int i=0; i<sizeof(callbacks)/sizeof(callbacks[0]); i++) {
    JsVar *cb = *callbacks[i];
    *callbacks[i] = NULL; // clear first so nothing else picks up a stale pointer
    jsvUnLock(cb);
  }
}

/*JSON{
  "type" : "EV_CUSTOM",
  "generate" : "jswrap_esp32_wifi_eventHandler"
}*/
/** EV_CUSTOM handler (interpreter task): unpack an EVC_WIFI event that one of the ESP-IDF
 * callbacks posted from another task, and process it. */
void jswrap_esp32_wifi_eventHandler(IOEventFlags eventFlags, uint8_t *data, int length) {
  NOT_USED(eventFlags);
  if (length < WIFI_EVENT_HDR_LEN) return;
  IOCustomEventFlags customFlags;
  memcpy(&customFlags, data, WIFI_EVENT_HDR_LEN); // data may not be aligned
  if ((customFlags & EVC_TYPE_MASK) != EVC_WIFI) return;
  WifiQueueMsg msg;
  memset(&msg, 0, sizeof(msg));
  msg.type = (WifiQueueType)((customFlags >> EVC_DATA_SHIFT) & 0xFF);
  int len = wifiPayloadSize(msg.type);
  if (length - WIFI_EVENT_HDR_LEN != len) {
    jsWarn("Wifi: bad event length %d for type %d", length, (int)msg.type);
    return;
  }
  memcpy(&msg.u, &data[WIFI_EVENT_HDR_LEN], len);
  wifi_process_msg(&msg);
  if (g_wifiQueueOverflow) {
    g_wifiQueueOverflow = false;
    jsWarn("Wifi: event queue full, some events were dropped");
  }
}

void jswrap_wifi_disconnect(JsVar *jsCallback) {
  // We save the callback function so that it can subsequently invoked.  Then we execute the
  // ESP-IDF function to disconnect us from the access point.  The thinking is that will result
  // in a subsequent event which we will detect and use to call the callback.
  //
  esp_err_t err;
  // Free any existing callback, then register new callback
  jsvUnLock(g_jsDisconnectCallback);
  g_jsDisconnectCallback = NULL;

  // Check that the callback is a good callback if supplied.
  if (jsCallback != NULL && !jsvIsUndefined(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  // Call the ESP-IDF to disconnect us from the access point.
  jsDebug(DBG_INFO, "Disconnecting.....\n");

  // turn off auto-connect
  g_connectAfterStaStart = false;
  g_retryCounter = 0; // flag so we don't attempt to reconnect
  bool wasConnected = g_isStaConnected;
  err = esp_wifi_disconnect();
  if (err != ESP_OK) {
    jsDebug(DBG_INFO, "jswrap_wifi_disconnect: esp_wifi_disconnect rc=%d(%s)\n", err,wifiErrorToString(err));
  }
  if (!jsvIsFunction(jsCallback)) return;
  if (wasConnected && err == ESP_OK) {
    // A WIFI_EVENT_STA_DISCONNECTED will follow - call the callback from there (WQ_STA_DISCONNECTED)
    g_jsDisconnectCallback = jsvLockAgain(jsCallback);
  } else {
    // Not connected (or disconnect failed): no event will come, so call back right away
    jsiQueueEvents(NULL, jsCallback, NULL, 0);
  }
}

void jswrap_wifi_stopAP(JsVar *jsCallback) {
  // handle the callback parameter
  if (jsCallback != NULL && !jsvIsUndefined(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  // Change operating mode intelligently.  We want to remove us from being
  // an access point but if we are also a station, we want to preserve that.
  esp_err_t err;
  wifi_mode_t mode;
  err = esp_wifi_get_mode(&mode);
  switch(mode) {
    case WIFI_MODE_NULL:
    case WIFI_MODE_STA:
      break;
    case WIFI_MODE_AP:
      mode = WIFI_MODE_NULL;
      break;
    case WIFI_MODE_APSTA:
      mode = WIFI_MODE_STA;
      break;
    default:
      break;
  }
  err = esp_wifi_set_mode(mode);
  if (err != ESP_OK) {
    jsDebug(DBG_INFO, "jswrap_wifi_stopAP: esp_wifi_set_mode rc=%d(%s)\n", err,wifiErrorToString(err));
  }

  if (jsvIsFunction(jsCallback)) {
    jsiQueueEvents(NULL, jsCallback, NULL, 0);
  }
}

void jswrap_wifi_connect(
    JsVar *jsSsid,
    JsVar *jsOptions,
    JsVar *jsCallback
  ) {

  jsDebug(DBG_INFO, "jswrap_wifi_connect: entry\n");

  // Check that the ssid value isn't obviously in error.
  if (!jsvIsString(jsSsid)) {
    jsExceptionHere(JSET_ERROR, "No SSID provided");
    return;
  }

  // Create SSID string
  char ssid[33];
  memset(ssid, 0, sizeof(ssid));
  jsvGetString(jsSsid, ssid, sizeof(ssid)-1);

  // Make sure jsOptions is NULL or an object
  if (jsOptions != NULL && !jsvIsObject(jsOptions)) {
    EXPECT_OPT_EXCEPTION(jsOptions);
    return;
  }

  // Check callback
  jsvUnLock(g_jsGotIpCallback);
  g_jsGotIpCallback = NULL;
  if (jsCallback != NULL && !jsvIsUndefined(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  // Clear disconnect callback to prevent disconnection from disabling station mode
  jsvUnLock(g_jsDisconnectCallback);
  g_jsDisconnectCallback = NULL;

  // Get the optional password
  char password[65];
  bool allChannels = false;
  memset(password, 0, sizeof(password));
  if (jsOptions != NULL) {
    JsVar *jsPassword = jsvObjectGetChildIfExists(jsOptions, "password");
    if (jsPassword != NULL && !jsvIsString(jsPassword)) {
      jsExceptionHere(JSET_ERROR, "Expecting options.password to be a string but got %t", jsPassword);
      jsvUnLock(jsPassword);
      return;
    }
    if (jsPassword != NULL) {
      jsvGetString(jsPassword, password, sizeof(password)-1);
    } else {
      password[0] = '\0';
    }
    jsvUnLock(jsPassword);
    allChannels = jsvObjectGetBoolChild(jsOptions, "allChannels");
  }
  jsDebug(DBG_INFO, "jswrap_wifi_connect: SSID '%s', password '%s', Callback done\n", ssid, password);

  // At this point, we have the ssid in "ssid" and the password in "password".
  // Perform an esp_wifi_set_mode
  wifi_mode_t mode;
  esp_err_t err;
  err = esp_wifi_get_mode(&mode);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_connect: esp_wifi_get_mode: %d(%s)", err,wifiErrorToString(err));
    return;
  }
  wifi_mode_t oldMode = mode;
  switch(oldMode) {
    case WIFI_MODE_NULL:
    case WIFI_MODE_STA:
      mode = WIFI_MODE_STA;
      break;
    case WIFI_MODE_APSTA:
    case WIFI_MODE_AP:
#if CONFIG_IDF_TARGET_ESP32C3
      mode = WIFI_MODE_STA; // C3 doesn't like AP and station at once
#else
      mode = WIFI_MODE_APSTA;
#endif
      break;
    default:
      jsError( "jswrap_wifi_connect: Unexpected mode type: %d", mode);
      break;
  }

  jsDebug(DBG_INFO, "jswrap_wifi_connect: mode %s -> %s\n", wifiModeToString(oldMode), wifiModeToString(mode));

  err = esp_wifi_set_mode(mode);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_connect: esp_wifi_set_mode: %d(%s), mode=%d", err, wifiErrorToString(err), mode);
    return;
  }
  jsDebug(DBG_INFO, "jswrap_wifi_connect: esp_wifi_set_mode done\n");

  // Perform a an esp_wifi_set_config
  wifi_config_t staConfig;
  memset(&staConfig, 0, sizeof(staConfig));
  memcpy(staConfig.sta.ssid, ssid, sizeof(staConfig.sta.ssid));
  memcpy(staConfig.sta.password, password, sizeof(staConfig.sta.password));
  staConfig.sta.bssid_set = false;
  staConfig.sta.scan_method = allChannels ? WIFI_ALL_CHANNEL_SCAN : WIFI_FAST_SCAN; // force a full scan
  staConfig.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL; // default
  // .threshold.rssi/.threshold.authmode set as 0 - these are then ignored

  err = esp_wifi_set_config(ESP_IF_WIFI_STA,  &staConfig);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_connect: esp_wifi_set_config: %d(%s)", err,wifiErrorToString(err));
    return;
  }
  jsDebug(DBG_INFO, "jswrap_wifi_connect: esp_wifi_set_config done\n");

  // Attempt to reconnect 3 times, just in case
  g_retryCounter = 3;
  /* If we were already connected in station mode, force a disconnect so
  we reconnect. g_retryCounter meant we won't fail immediately on disconnect
  but will reconnect */
  if (g_isStaConnected) {
    jsDebug(DBG_INFO, "jswrap_wifi_connect: disconnecting so we can reconnect\n");
    esp_wifi_disconnect();
  } else if (g_isStaStarted) {
    // Scanning or APSTA operation may already have started the station.
    // In that case esp_wifi_start() will not generate another STA_START event.
    err = esp_wifi_connect();
    if (err != ESP_OK) {
      jsError( "jswrap_wifi_connect: esp_wifi_connect: %d(%s)", err,wifiErrorToString(err));
      return;
    }
  } else { // station not started - call esp_wifi_start
    // Perform an esp_wifi_start
    jsDebug(DBG_INFO, "jswrap_wifi_connect: esp_wifi_start %s\n",ssid);
    g_connectAfterStaStart = true;
    err = esp_wifi_start();
    if (err != ESP_OK) {
      g_connectAfterStaStart = false;
      jsError( "jswrap_wifi_connect: esp_wifi_start: %d(%s)", err,wifiErrorToString(err));
      return;
    }
  }

  // Save the callback for later execution.
  g_jsGotIpCallback = jsvLockAgainSafe(jsCallback);
  // A stopped station connects from STA_START; an already started station connects above.
}

void jswrap_wifi_scan(JsVar *jsCallback, JsVar *jsOptions) {
  // If we have a saved scan callback function we must be scanning already
  if (g_jsScanCallback != NULL) {
    jsExceptionHere(JSET_ERROR, "A scan is already in progress");
    return;
  }

  // Check and save callback
  if (!jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  bool isActive = true; // default
  if (jsvIsObject(jsOptions)) {
    if (jsvObjectGetBoolChild(jsOptions, "passive"))
      isActive = false;
  }

  // We need to be in some kind of a station mode in order to perform a scan
  // Now we determine the mode we are currently in and set our new mode appropriately.
  // NULL -> STA
  // STA -> STA
  // AP -> APSTA
  // APSTA -> APSTA
  wifi_mode_t mode;
  esp_err_t err = esp_wifi_get_mode(&mode);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_scan: esp_wifi_get_mode: %d(%s)", err,wifiErrorToString(err));
    return;
  }

  switch(mode) {
    case WIFI_MODE_NULL:
      mode = WIFI_MODE_STA;
      break;
    case WIFI_MODE_STA:
      break;
    case WIFI_MODE_AP:
      mode = WIFI_MODE_APSTA;
      break;
    case WIFI_MODE_APSTA:
      break;
    default:
      jsError( "Unknown mode %d", mode);
      break;
  }

  err = esp_wifi_set_mode(mode);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_scan: esp_wifi_set_mode: %d(%s)", err,wifiErrorToString(err));
    return;
  }

  g_jsScanCallback = jsvLockAgainSafe(jsCallback);

  // Perform an esp_wifi_start
  err = esp_wifi_start();
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_scan: esp_wifi_start: %d(%s)", err,wifiErrorToString(err));
    jsvUnLock(g_jsScanCallback);
    g_jsScanCallback = NULL;
    return;
  }

  wifi_scan_config_t scanConf = {
     .ssid = NULL,
     .bssid = NULL,
     .channel = 0, // all channels
     .scan_type = isActive ? WIFI_SCAN_TYPE_ACTIVE : WIFI_SCAN_TYPE_PASSIVE, // WIFI_SCAN_TYPE_ACTIVE is the default
     .show_hidden = true
  };
  err = esp_wifi_scan_start(&scanConf, false); // Don't block for scan.
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_scan: esp_wifi_scan_start: %d(%s)", err,wifiErrorToString(err));
    jsvUnLock(g_jsScanCallback);
    g_jsScanCallback = NULL;
    return;
  }
  // When the scan completes, we will be notified by an arriving event that is handled
  // in the event handler.  The event handler will see that we have a callback function
  // registered and will invoke that callback at that time.
}

void jswrap_wifi_startAP(
    JsVar *jsSsid,     //!< The network SSID that we will use to listen as.
    JsVar *jsOptions,  //!< Configuration options.
    JsVar *jsCallback  //!< A callback to be invoked when completed.
  ) {

  // Check callback.  It is invalid if it is defined and not a function.
  if (jsCallback != NULL && !jsvIsUndefined(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  // Validate that the SSID value is provided and is a string.
  if (!jsvIsString(jsSsid)) {
      jsExceptionHere(JSET_ERROR, "No SSID");
    return;
  }

  // Make sure jsOptions is NULL or an object
  if (jsOptions != NULL && !jsvIsNull(jsOptions) && !jsvIsObject(jsOptions)) {
    EXPECT_OPT_EXCEPTION(jsOptions);
    return;
  }

  // Check callback
  jsvUnLock(g_jsAPStartedCallback);
  g_jsAPStartedCallback = NULL;
  if (jsCallback != NULL && !jsvIsUndefined(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return;
  }

  wifi_ap_config_t apConfig;
  bzero(&apConfig, sizeof(apConfig));
  apConfig.ssid_hidden     = 0;
  apConfig.beacon_interval = 100;
  apConfig.channel         = 0;
  apConfig.authmode        = WIFI_AUTH_OPEN;
  apConfig.max_connection  = 4;
  apConfig.ssid_len        = (uint8_t)jsvGetString(jsSsid, (char *)apConfig.ssid, sizeof(apConfig.ssid));
  strcpy(apConfig.password, "");

  if (jsvIsObject(jsOptions)) {
    // Handle channel
    JsVar *jsChan = jsvObjectGetChildIfExists(jsOptions, "channel");
    if (jsvIsInt(jsChan)) {
      int chan = jsvGetInteger(jsChan);
      if (chan >= 1 && chan <= 13) {
        apConfig.channel = (uint8_t)chan;
      }
    }
    jsvUnLock(jsChan);

    // Handle password
    JsVar *jsPassword = jsvObjectGetChildIfExists(jsOptions, "password");
    if (jsPassword != NULL) {
      if (!jsvIsString(jsPassword) || jsvGetStringLength(jsPassword) < 8) {
        jsExceptionHere(JSET_ERROR, "Password must be string of at least 8 characters");
        jsvUnLock(jsPassword);
        return;
      }
      jsvGetString(jsPassword, (char *)apConfig.password, sizeof(apConfig.password)-1);
    }

    // Handle the authMode
    JsVar *jsAuth = jsvObjectGetChildIfExists(jsOptions, "authMode");
    if (jsvIsString(jsAuth)) {
      if (jsvIsStringEqual(jsAuth, "open")) {
        apConfig.authmode = WIFI_AUTH_OPEN;
      } else if (jsvIsStringEqual(jsAuth, "wpa2")) {
        apConfig.authmode = WIFI_AUTH_WPA2_PSK;
      } else if (jsvIsStringEqual(jsAuth, "wpa")) {
        apConfig.authmode = WIFI_AUTH_WPA_PSK;
      } else if (jsvIsStringEqual(jsAuth, "wpa_wpa2")) {
        apConfig.authmode = WIFI_AUTH_WPA_WPA2_PSK;
      } else {
        jsvUnLock(jsAuth);
        jsExceptionHere(JSET_ERROR, "Unknown authMode value");
        return;
      }
    } else {
    // no explicit auth mode, set according to presence of password
      if (strlen(apConfig.password) == 0) {
        apConfig.authmode = WIFI_AUTH_OPEN;
      } else {
        apConfig.authmode = WIFI_AUTH_WPA2_PSK;
      }
    }

    jsvUnLock(jsAuth);

    // Make sure password and authMode match
    if (apConfig.authmode != WIFI_AUTH_OPEN && strlen(apConfig.password) == 0) {
      jsExceptionHere(JSET_ERROR, "Password not set but authMode not open");
      return;
    }

    // Make sure that if authmode is explicitly open then there is NO password supplied.
    if (apConfig.authmode == WIFI_AUTH_OPEN && strlen(apConfig.password) > 0) {
      jsExceptionHere(JSET_ERROR, "Auth mode set to open but password supplied");
      return;
    }
  } // End we have an options structure

  esp_err_t err;
  // set callback
  if (jsvIsFunction(jsCallback)) {
    g_jsAPStartedCallback = jsvLockAgainSafe(jsCallback);
  }

  wifi_mode_t mode;
  err = esp_wifi_get_mode(&mode);
#if CONFIG_IDF_TARGET_ESP32C3
  if (mode == WIFI_MODE_STA) mode = WIFI_MODE_NULL; // C3 doesn't like AP and station at once
#endif
  err = esp_wifi_set_mode( mode | WIFI_MODE_AP);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_startAP: esp_wifi_set_mode: %d(%s)", err,wifiErrorToString(err));
    queueWifiCallbackAndUnLock(&g_jsAPStartedCallback, jsvNewFromString(wifiErrorToString(err)), NULL);
    return;
  }

  err = esp_wifi_set_config(WIFI_IF_AP, (wifi_config_t *)&apConfig);
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_startAP: wifi_set_config: %d - ssid=%.*s, password=%s, authMode=%d, maxConnections=%d, beacon=%d, channel=%d",
      err, apConfig.ssid_len, apConfig.ssid, apConfig.password, apConfig.authmode, apConfig.max_connection, apConfig.beacon_interval, apConfig.channel);
    queueWifiCallbackAndUnLock(&g_jsAPStartedCallback, jsvNewFromString(wifiErrorToString(err)), NULL);
    return;
  }

  // Perform an esp_wifi_start
  err = esp_wifi_start();
  if (err != ESP_OK) {
    jsError( "jswrap_wifi_startAP: esp_wifi_start: %d(%s)", err,wifiErrorToString(err));
    queueWifiCallbackAndUnLock(&g_jsAPStartedCallback, jsvNewFromString(wifiErrorToString(err)), NULL);
    return;
  }
}


JsVar *jswrap_wifi_getStatus(JsVar *jsCallback) {
  // Check callback
  if (jsCallback != NULL && !jsvIsNull(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return NULL;
  }
  // We have to determine the following information:
  //
  // - [done] The status of the station interface
  // - [    ] The status of the access point interface
  // - [done] The current mode of operation
  // - [    ] The physical modulation
  // - [done] The power save type
  // - [    ] The save mode
  //
  // For the status of the station and access point interfaces, we don't know how to get those
  // but have asked here: http://esp32.com/viewtopic.php?f=13&t=330

  // Get the current mode of operation.
  wifi_mode_t mode;
  esp_wifi_get_mode(&mode);

  // Get the current power save type
  wifi_ps_type_t psType;
  esp_wifi_get_ps(&psType);
  char *psTypeStr;
  switch(psType) {
  case WIFI_PS_MIN_MODEM:
    psTypeStr = "min_modem";
    break;
  case WIFI_PS_MAX_MODEM:
    psTypeStr = "max_modem";
    break;
  case WIFI_PS_NONE:
    psTypeStr = "none";
    break;
  default:
    psTypeStr = "unknown";
    break;
  }

  JsVar *jsWiFiStatus = jsvNewObject();
  if (g_isStaConnected) {
    jsvObjectSetStringChild(jsWiFiStatus, "station", "connected");

    if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
      wifi_ap_record_t ap_info;
      esp_wifi_sta_get_ap_info(&ap_info);
      char buf[35];

      // SSID of AP
      strncpy(buf, ap_info.ssid, sizeof(buf));
      buf[34] = 0;
      jsvObjectSetStringChild(jsWiFiStatus, "ssid", buf);

      // MAC address of AP
      sprintf(buf, MACSTR, MAC2STR(ap_info.bssid));
      buf[18] = 0;
      jsvObjectSetStringChild(jsWiFiStatus, "bssid", buf);

      // Channel of AP
      jsvObjectSetIntChild(jsWiFiStatus, "channel", ap_info.primary);

      // RSSI
      jsvObjectSetIntChild(jsWiFiStatus, "rssi", ap_info.rssi);

      // HT mode
      jsvObjectSetStringChild(jsWiFiStatus, "htMode", htModeToString(ap_info.second));

      // Auth mode
      jsvObjectSetStringChild(jsWiFiStatus, "authMode", authModeToString(g_lastEventStaConnected.authmode));

      /* Later version
       * // Pairwise cipher
       * jsvObjectSetChildAndUnLock(jsWiFiStatus, "pairwiseCipher",
       *   jsvNewFromString(cipherTypeToString(ap_info.pairwise_cipher)));
       *
       * // Group cipher
       * jsvObjectSetChildAndUnLock(jsWiFiStatus, "groupCipher",
       *   jsvNewFromString(cipherTypeToString(ap_info.group_cipher)));
       */
    }

  } else {
    jsvObjectSetStringChild(jsWiFiStatus, "station", wifiReasonToString(g_lastEventStaDisconnected.reason));
  }
  // if wifi hasn't started, return NULL
  if (!g_isAPStarted && !g_isStaConnected)
    mode = WIFI_MODE_NULL;
  jsvObjectSetStringChild(jsWiFiStatus, "mode", wifiModeToString(mode));
  jsvObjectSetStringChild(jsWiFiStatus, "powersave", psTypeStr);

  // Schedule callback if a function was provided
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[1];
    params[0] = jsWiFiStatus;
    jsiQueueEvents(NULL, jsCallback, params, 1);
  }
  return jsWiFiStatus;
}


void jswrap_wifi_setConfig(JsVar *jsSettings) {
  // Make sure jsSetings an object
  if (!jsvIsObject(jsSettings)) {
    EXPECT_OPT_EXCEPTION(jsSettings);
    return;
  }

  // phy setting
  JsVar *jsPhy = jsvObjectGetChildIfExists(jsSettings, "phy");
  if (jsvIsString(jsPhy)) {
    if (jsvIsStringEqual(jsPhy, "11b")) {
      esp_wifi_set_protocol(WIFI_IF_AP,WIFI_PROTOCOL_11B);
    } else if (jsvIsStringEqual(jsPhy, "11g")) {
      esp_wifi_set_protocol(WIFI_IF_AP,WIFI_PROTOCOL_11B| WIFI_PROTOCOL_11G);
    } else if (jsvIsStringEqual(jsPhy, "11n")) {
      esp_wifi_set_protocol(WIFI_IF_AP,WIFI_PROTOCOL_11B| WIFI_PROTOCOL_11G|WIFI_PROTOCOL_11N);
    } else {
      jsvUnLock(jsPhy);
      jsExceptionHere(JSET_ERROR, "Unknown phy mode");
      return;
    }
  }
  jsvUnLock(jsPhy);

  // powersave setting
  // Call esp_wifi_set_ps(WIFI_PS_MIN_MODEM) to enable Modem-sleep minimum power save mode or esp_wifi_set_ps(WIFI_PS_MAX_MODEM)
  JsVar *jsPowerSave = jsvObjectGetChildIfExists(jsSettings, "powersave");
  if (jsvIsString(jsPowerSave)) {
    if (jsvIsStringEqual(jsPowerSave, "none")) {
      esp_wifi_set_ps(WIFI_PS_NONE);
    } else if (jsvIsStringEqual(jsPowerSave, "min")) {
      esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    } else if (jsvIsStringEqual(jsPowerSave, "max")) {
      esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    } else {
      jsvUnLock(jsPowerSave);
      jsExceptionHere(JSET_ERROR, "Unknown powersave mode");
      return;
    }
  }
  jsvUnLock(jsPowerSave);
}

JsVar *jswrap_wifi_getDetails(JsVar *jsCallback) {
  // Check callback
  if (jsCallback != NULL && !jsvIsNull(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return NULL;
  }

  JsVar *jsDetails = jsvNewObject();
  if (g_isStaConnected == true) {
    wifi_sta_config_t config;
    esp_wifi_get_config(WIFI_IF_STA, (wifi_config_t *)&config);
    char buf[65];

    // ssid
    strncpy(buf, (char *)config.ssid, 32);
    buf[32] = 0;
    jsvObjectSetStringChild(jsDetails, "ssid", buf);

    // password
    strncpy(buf, (char *)config.password, 64);
    buf[64] = 0;
    jsvObjectSetStringChild(jsDetails, "password", (char *)config.password);

    // Status
    jsvObjectSetStringChild(jsDetails, "status", "connected");

    // Authmode
    jsvObjectSetStringChild(jsDetails, "authMode", authModeToString(g_lastEventStaConnected.authmode));
  } else {
    // Status
    jsvObjectSetStringChild(jsDetails, "status", wifiReasonToString(g_lastEventStaDisconnected.reason));
  }

  // Schedule callback if a function was provided
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[1];
    params[0] = jsDetails;
    jsiQueueEvents(NULL, jsCallback, params, 1);
  }
  return jsDetails;
}


JsVar *jswrap_wifi_getAPDetails(JsVar *jsCallback) {
  // Check callback
  if (jsCallback != NULL && !jsvIsNull(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return NULL;
  }

  JsVar *jsDetails = jsvNewObject();

  wifi_ap_config_t config;
  esp_wifi_get_config(WIFI_IF_AP, (wifi_config_t *)&config);
  jsvObjectSetStringChild(jsDetails, "authMode", authModeToString(config.authmode));
  jsvObjectSetBoolChild(jsDetails, "hidden", config.ssid_hidden);
  jsvObjectSetIntChild(jsDetails, "maxConn", config.max_connection);

  char buf[65];

  // ssid
  strncpy(buf, (char *)config.ssid, 32);
  buf[32] = 0;
  jsvObjectSetStringChild(jsDetails, "ssid", buf);

  // password
  strncpy(buf, (char *)config.password, 64);
  buf[64] = 0;
  jsvObjectSetStringChild(jsDetails, "password", (char *)config.password);

  // Schedule callback if a function was provided
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[1];
    params[0] = jsDetails;
    jsiQueueEvents(NULL, jsCallback, params, 1);
  }
  return jsDetails;
}

void jswrap_wifi_save(JsVar *what) {
  jsDebug(DBG_INFO, "Wifi.save\n");
  if (jsvIsString(what) && jsvIsStringEqual(what, "clear")) {
    JsVar *name = jsvNewFromString(WIFI_CONFIG_STORAGE_NAME);
    jswrap_storage_erase(name);
    jsvUnLock(name);
    jsDebug(DBG_INFO, "Wifi.save(clear)\n");
    return;
  }

  JsVar *o = jsvNewObject();
  if (!o) return;

  // station stuff
  wifi_sta_config_t sta_config;
  esp_wifi_get_config(WIFI_IF_STA, (wifi_config_t *)&sta_config);
  jsvObjectSetStringChild(o, "ssid", (char *)sta_config.ssid);
  jsvObjectSetStringChild(o, "password", (char *)sta_config.password);

  wifi_mode_t wifi_mode;
  esp_wifi_get_mode(&wifi_mode);
  jsvObjectSetIntChild(o, "mode", wifi_mode);

  //jsvObjectSetIntChild(o, "phyMode", wifi_get_phy_mode());
  wifi_ps_type_t psType;
  esp_wifi_get_ps(&psType);
  jsvObjectSetIntChild(o, "sleepType", psType);

  wifi_ap_config_t ap_config;
  esp_wifi_get_config(WIFI_IF_AP, (wifi_config_t *)&ap_config);

  jsvObjectSetStringChild(o, "ssidAP", (char *)ap_config.ssid);
  jsvObjectSetStringChild(o, "passwordAP", (char *) ap_config.password);
  jsvObjectSetIntChild(o, "authmodeAP", ap_config.authmode);
  jsvObjectSetIntChild(o, "hiddenAP", ap_config.ssid_hidden);
  jsvObjectSetIntChild(o, "channelAP", ap_config.channel);

  const char * hostname = NULL;
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_err_t err = esp_netif_get_hostname(netif, &hostname);
  jsDebug(DBG_INFO,"esp_netif_get_hostname: %s\n", wifiErrorToString(err));
  jsDebug(DBG_INFO,"hostname: %s\n", hostname);
  if (hostname) jsvObjectSetStringChild(o, "hostname", (char *) hostname);

  // save object
  JsVar *name = jsvNewFromString(WIFI_CONFIG_STORAGE_NAME);
  jswrap_storage_erase(name);
  jswrap_storage_write(name,o,0,0);
  jsvUnLock2(name,o);

  jsDebug(DBG_INFO, "Wifi.save: write completed\n");
}

void jswrap_wifi_restore(void) {
  jsDebug(DBG_INFO, "jswrap_wifi_restore\n");

#if CONFIG_IDF_TARGET_ESP32C3
  /* This was done to stop cheap supermini devices blowing themselves up,
  but I believe all the superminis being produced now are fine, and the broken
  ones seem to fail eventually regardless.  */
  esp_wifi_set_max_tx_power(66); // 16.5dBm (default is 20 - the max)
#endif

  JsVar *name = jsvNewFromString(WIFI_CONFIG_STORAGE_NAME);
  JsVar *o = jswrap_storage_readJSON(name, true);
  if (!o) { // no data
    jsDebug(DBG_INFO, "jswrap_wifi_restore: No data - not starting WiFi\n");
    jsvUnLock2(name,o);
    return;
  }

  JsVar *v;
  wifi_mode_t savedMode = jsvObjectGetIntegerChild(o,"mode");
  esp_wifi_set_mode(savedMode);

  wifi_config_t config;  // Unified config for IDF 5.x
  bzero(&config, sizeof(config));

  esp_err_t err;
  if (savedMode & WIFI_MODE_AP) {
    config.ap.authmode = jsvObjectGetIntegerChild(o,"authmodeAP");
    config.ap.ssid_hidden = jsvObjectGetIntegerChild(o,"hiddenAP");

    v = jsvObjectGetChildIfExists(o,"ssidAP");
    config.ap.ssid_len = jsvGetString(v, (char *)config.ap.ssid, sizeof(config.ap.ssid));
    jsvUnLock(v);

    v = jsvObjectGetChildIfExists(o,"passwordAP");
    jsvGetString(v, (char *)config.ap.password, sizeof(config.ap.password));
    jsvUnLock(v);

    config.ap.channel = jsvObjectGetIntegerChild(o,"channelAP");

    config.ap.max_connection = 4;
    config.ap.beacon_interval = 100;
    err = esp_wifi_set_config(WIFI_IF_AP, &config);  // Fixed: apConfig -> config
    jsDebug(DBG_INFO, "jswrap_wifi_restore: AP=%s\n", config.ap.ssid);
  }

  if (savedMode & WIFI_MODE_STA) {
    v = jsvObjectGetChildIfExists(o,"ssid");
    jsvGetString(v, (char *)config.sta.ssid, sizeof(config.sta.ssid));
    jsvUnLock(v);

    v = jsvObjectGetChildIfExists(o,"password");
    jsvGetString(v, (char *)config.sta.password, sizeof(config.sta.password));
    jsvUnLock(v);

    err = esp_wifi_set_config(ESP_IF_WIFI_STA, &config);  // Fixed ESP_IF_WIFI_STA
    jsDebug(DBG_INFO, "Wifi.restore: STA=%s\n", config.sta.ssid);
  }

  err = esp_wifi_start();
  if (err != ESP_OK) {
    jsError("jswrap_wifi_restore: esp_wifi_start: %d(%s)", err - ESP_ERR_WIFI_BASE, wifiErrorToString(err));
    jsvUnLock2(name,o);
    return;
  }

  if (savedMode & WIFI_MODE_STA) {
    v = jsvObjectGetChildIfExists(o,"hostname");
    if (v) {
      char hostname[64];
      jsvGetString(v, hostname, sizeof(hostname));
      jsDebug(DBG_INFO, "Wifi.restore: hostname=%s\n", hostname);
      esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
      if (netif) esp_netif_set_hostname(netif, hostname);
    }
    jsvUnLock(v);
  }

  if ((savedMode == WIFI_MODE_STA) || (savedMode == WIFI_MODE_APSTA)) {
    err = esp_wifi_connect();
    if (err != ESP_OK) {
      jsError("jswrap_wifi_restore: esp_wifi_connect: %d(%s)", err - ESP_ERR_WIFI_BASE, wifiErrorToString(err));
      jsvUnLock2(name,o);
      return;
    }
  } else {
    jsDebug(DBG_INFO, "Wifi: Both STA AND APSTA are off\n");
  }

  jsvUnLock2(name,o);
}

/**
 * Get the ip info for the given interface.  The interfaces are:
 * * TCPIP_ADAPTER_IF_STA - Station
 * * TCPIP_ADAPTER_IF_AP - Access Point
 */
static JsVar *getIPInfo(JsVar *jsCallback, int interface) {
  if (jsCallback && !jsvIsNull(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return NULL;
  }

  JsVar *jsIpInfo = jsvNewObject();
  if (!jsIpInfo) return NULL;  // Early out on OOM

  esp_netif_t *netif = esp_netif_get_handle_from_ifkey(
    interface == TCPIP_ADAPTER_IF_STA ? "WIFI_STA_DEF" : "WIFI_AP_DEF"
  );
  esp_netif_ip_info_t ipInfo;
  esp_err_t err = (netif) ? esp_netif_get_ip_info(netif, &ipInfo) : ESP_FAIL;
  // FIXME use esp_netif_get_all_ip6 here and return ipv6 address if we have it?
  if (err == ESP_OK) {
    jsvObjectSetChildAndUnLock(jsIpInfo, "ip",
      networkGetAddressAsString((uint8_t*)&ipInfo.ip, 4, 10, '.'));
    jsvObjectSetChildAndUnLock(jsIpInfo, "netmask",
      networkGetAddressAsString((uint8_t*)&ipInfo.netmask, 4, 10, '.'));
    jsvObjectSetChildAndUnLock(jsIpInfo, "gw",
      networkGetAddressAsString((uint8_t*)&ipInfo.gw, 4, 10, '.'));
  }

  // MAC always succeeds
  uint8_t mac[6];
  wifi_interface_t wifif = interface == TCPIP_ADAPTER_IF_STA ? WIFI_IF_STA : WIFI_IF_AP;
  esp_wifi_get_mac(wifif, mac);
  char macStr[18];
  sprintf(macStr, MACSTR, MAC2STR(mac));
  jsvObjectSetStringChild(jsIpInfo, "mac", macStr);

  // Callback
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[2] = {jsvNewWithFlags(JSV_NULL), jsIpInfo};
    jsiQueueEvents(NULL, jsCallback, params, 2);
    jsvUnLock(params[0]);
  }

  return jsIpInfo;

}

JsVar *jswrap_wifi_getIP(JsVar *jsCallback) {
  JsVar *jsIpInfo = getIPInfo(jsCallback, TCPIP_ADAPTER_IF_STA);
  return jsIpInfo;
}

JsVar *jswrap_wifi_getAPIP(JsVar *jsCallback) {
  JsVar *jsIpInfo = getIPInfo(jsCallback, TCPIP_ADAPTER_IF_AP);
  return jsIpInfo;
}

JsVar *jswrap_wifi_getHostname(JsVar *jsCallback) {
  // Check callback
  if (jsCallback != NULL && !jsvIsNull(jsCallback) && !jsvIsFunction(jsCallback)) {
    EXPECT_CB_EXCEPTION(jsCallback);
    return NULL;
  }

  const char *hostname = NULL;
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");

  if (netif != NULL) {
    esp_err_t err = esp_netif_get_hostname(netif, &hostname);
    if (err != ESP_OK || hostname == NULL) {
      hostname = "";
    }
  } else {
    hostname = "";
  }
  JsVar *jsHostname = jsvNewFromString(hostname ? hostname : "");

  // Schedule callback if a function was provided
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[1];
    params[0] = jsHostname;
    jsiQueueEvents(NULL, jsCallback, params, 1);
  }
  return jsHostname;
}

void jswrap_wifi_setHostname(JsVar *jsHostname, JsVar *jsCallback) {
  char hostname[256];
  jsvGetString(jsHostname, hostname, sizeof(hostname));
  jsDebug(DBG_INFO, "Wifi.setHostname: %s\n", hostname);

  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (netif != NULL) {
    esp_err_t err = esp_netif_set_hostname(netif, hostname);
    if (err != ESP_OK) {
      jsExceptionHere(JSET_ERROR, "Failed to set hostname");
    }
  }

  // now update mDNS
  startMDNS(hostname);

  if (jsvIsFunction(jsCallback)) {
    jsiQueueEvents(0, jsCallback, 0, 0);
  }
}

// Called on the esp_ping task, NOT the interpreter task: copy the numbers and queue them, no JsVars.
static void emit_espruino_ping_event(esp_ping_handle_t hdl, uint32_t elapsed_time) {
  WifiQueueMsg msg;
  memset(&msg, 0, sizeof(msg));
  msg.type = WQ_PING;
  esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &msg.u.ping.transmitted, sizeof(uint32_t));
  esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &msg.u.ping.received, sizeof(uint32_t));
  esp_ping_get_profile(hdl, ESP_PING_PROF_DURATION, &msg.u.ping.totalTimeMs, sizeof(uint32_t));
  esp_ping_get_profile(hdl, ESP_PING_PROF_SIZE, &msg.u.ping.bytesReceived, sizeof(uint32_t));
  msg.u.ping.elapsedMs = elapsed_time;
  wifiQueuePost(&msg);
}

// IDF v5 Callback: Executed on successful ICMP Echo Reply
static void esp5_ping_on_success(esp_ping_handle_t hdl, void *args) {
  uint32_t elapsed_time = 0;
  esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed_time, sizeof(elapsed_time));
  emit_espruino_ping_event(hdl, elapsed_time);
}

// IDF v5 Callback: Executed if a packet drops or times out
static void esp5_ping_on_timeout(esp_ping_handle_t hdl, void *args) {
  emit_espruino_ping_event(hdl, 0);
}

// IDF v5 Callback: Executed when 'ping_count' runs out or session stops
static void esp5_ping_on_end(esp_ping_handle_t hdl, void *args) {
  esp_ping_delete_session(hdl);
}

void jswrap_wifi_ping(
    JsVar *ipAddr,      //!< A string representation of an IP address.
    JsVar *pingCallback //!< Optional callback function.
) {
  // If the parameter is a string, get the IP address from the string representation.
  ip_addr_t ip;
  if (jsvIsString(ipAddr)) {
    char ipString[40];
    jsvGetString(ipAddr, ipString, sizeof(ipString)-1);
    if (!stringToIP(&ip, ipString)) {
      jsExceptionHere(JSET_ERROR, "%q not a valid IP address", ipAddr);
      return;
    }
  } else { // Invalid parameter type
    jsExceptionHere(JSET_ERROR, "IP address must be string");
    return;
  }
  jsDebug(DBG_INFO, "jswrap_wifi_ping(%q)\n", ipToString(&ip));

  // The results of a running session go to g_jsPingCallback, so it can't be replaced meanwhile
  if (wifiPingInProgress()) {
    jsExceptionHere(JSET_ERROR, "A ping is already in progress");
    return;
  }

  // Validate and handle the callback binding
  if (jsvIsUndefined(pingCallback) || jsvIsNull(pingCallback)) {
    jsvUnLock(g_jsPingCallback);
    g_jsPingCallback = NULL;
  } else if (!jsvIsFunction(pingCallback)) {
    jsExceptionHere(JSET_ERROR, "Callback is not a function");
    return;
  } else {
    jsvUnLock(g_jsPingCallback);
    g_jsPingCallback = pingCallback;
    jsvLockAgainSafe(g_jsPingCallback);
  }

  // We now have an IP address to ping ... so ping.

  esp_ping_config_t ping_config = ESP_PING_DEFAULT_CONFIG();
  // Run above Espruino's priority-5 interpreter on single-core targets.
  ping_config.task_prio = 6;
  // Assign the target container cleanly to the session configuration
  ping_config.target_addr = ip;
  ping_config.count = WIFI_PING_COUNT;
  ping_config.timeout_ms = WIFI_PING_TIMEOUT_MS;
  ping_config.interval_ms = WIFI_PING_INTERVAL_MS;
  esp_ping_callbacks_t cbs = {
    .on_ping_success = esp5_ping_on_success,
    .on_ping_timeout = esp5_ping_on_timeout,
    .on_ping_end = esp5_ping_on_end,
    .cb_args = NULL
  };
  esp_ping_handle_t ping_handle;
  if (esp_ping_new_session(&ping_config, &cbs, &ping_handle) == ESP_OK) {
    g_pingActive = true; // before the start, so the first result can't be handled before this is set
    g_pingStartTime = jshGetSystemTime();
    esp_ping_start(ping_handle);
  } else {
    jsExceptionHere(JSET_ERROR, "Failed to initialize ping session");
  }
}

void jswrap_wifi_setSNTP(JsVar *jsServer, JsVar *jsZone) {
  if (!jsvIsString(jsZone)) {
    jsExceptionHere(JSET_ERROR, "Zone is not a string");
    return;
  }

  if (!jsvIsString(jsServer)) {
    jsExceptionHere(JSET_ERROR, "Server is not a string");
    return;
  }
  char zone[64];
  jsvGetString(jsZone, zone, 64);

  char server[64];
  jsvGetString(jsServer, server, 64);

  setenv("TZ", zone, 1);
  tzset();

  if (esp_sntp_enabled()) {
    esp_sntp_stop();
  }

  sntp_setoperatingmode(SNTP_OPMODE_POLL);
  sntp_setservername(0, server);
  sntp_init();
  jsDebug(DBG_INFO, "SNTP: %s %s\n", server, zone);
}

/**
 * Handle a response from dns_gethostbyname.
 * For lookups that were not answered immediately this is called on the lwIP tcpip_thread, NOT the
 * interpreter task, so just copy the result and queue it. wifi_dns_result_to_js() then invokes the
 * JS callback (the callback gets the IP address as a parameter).
 */
static void dnsFoundCallback(
    const char *hostname,    //!< The hostname that was converted to an IP address.
    const ip_addr_t *ipAddr, //!< The ip address retrieved.  This may be 0.
    void *arg                //!< Parameter passed in from espconn_gethostbyname.
  ) {
  UNUSED(hostname);
  UNUSED(arg);
  WifiQueueMsg msg;
  memset(&msg, 0, sizeof(msg));
  msg.type = WQ_DNS_RESULT;
  if (ipAddr) {
    msg.u.dns.valid = true;
    msg.u.dns.ip = *ipAddr;
  }
  wifiQueuePost(&msg);
}

void jswrap_wifi_getHostByName(
    JsVar *jsHostname,
    JsVar *jsCallback
) {
  ip_addr_t ipAddr;
  char hostname[256];

  jsDebug(DBG_INFO, "Wifi.getHostByName\n");

  if (!jsvIsString(jsHostname)) {
    jsExceptionHere(JSET_ERROR, "Hostname parameter is not a string");
    return;
  }
  if (!jsvIsFunction(jsCallback)) {
    jsExceptionHere(JSET_ERROR, "Callback is not a function");
    return;
  }
  // The callback is kept until the answer (or failure) arrives, so only one lookup at a time
  if (g_jsHostByNameCallback != NULL) {
    jsExceptionHere(JSET_ERROR, "A DNS lookup is already in progress");
    return;
  }
  g_jsHostByNameCallback = jsvLockAgainSafe(jsCallback);

  jsvGetString(jsHostname, hostname, sizeof(hostname));

  // IDF 4/5: show current DNS server via ESP‑NETIF (FIXME: Only do if debug enabled?)
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_dns_info_t dns_info;
    esp_err_t ret = esp_netif_get_dns_info(sta, ESP_NETIF_DNS_MAIN, &dns_info);
    if (ret == ESP_OK) {
      jsDebug(DBG_INFO,"DNS server: %v\n", espipToString(&dns_info.ip));
    } else {
      jsDebug(DBG_INFO, "esp_netif_get_dns_info: %d\n", ret);
    }

  jsDebug(DBG_INFO, "Wifi.getHostByName: %s\n", hostname);
  esp_err_t err = dns_gethostbyname(hostname, &ipAddr, dnsFoundCallback, NULL);
  if (err) jsDebug(DBG_INFO,"err = %d (%s)\n", err, esp_err_to_name(err));
  if (err == ESP_OK) {
    jsDebug(DBG_INFO, "Already resolved\n");
    wifi_dns_result_to_js(&ipAddr); // already on the interpreter task, no need to queue
  } else if (err == ERR_INPROGRESS) {
    jsDebug(DBG_INFO,"DNS query in progress (ERR_INPROGRESS)\n");
  } else {
    jsDebug(DBG_INFO,"DNS lookup failed: %d from dns_gethostbyname\n", err);
    // no callback will come
    if (g_jsHostByNameCallback != NULL) {
      JsVar *params[1] = { jsvNewNull() };
      jsiQueueEvents(NULL, g_jsHostByNameCallback, params, 1);
      jsvUnLock2(params[0], g_jsHostByNameCallback);
      g_jsHostByNameCallback = NULL;
    }
  }
}

// worker for jswrap_wifi_setIP and jswrap_wifi_setAPIP
static void setIP(JsVar *jsSettings, JsVar *jsCallback, int interface) {
  char ipTmp[20];
  int len = 0;
  esp_err_t err;
  esp_netif_ip_info_t info;
  memset(&info, 0, sizeof(info));

// first check parameter
  if (!jsvIsObject(jsSettings)) {
    EXPECT_OPT_EXCEPTION(jsSettings);
    return;
  }

// get,check and store ip
  JsVar *jsIP = jsvObjectGetChildIfExists(jsSettings, "ip");
  if (jsIP != NULL && !jsvIsString(jsIP)) {
      EXPECT_OPT_EXCEPTION(jsIP);
      jsvUnLock(jsIP);
      return;
  }
  jsvGetString(jsIP, ipTmp, sizeof(ipTmp)-1);
  info.ip.addr = networkParseIPv4Address(ipTmp);
  if ( info.ip.addr  == 0) {
    jsExceptionHere(JSET_ERROR, "Not a valid IP address");
    jsvUnLock(jsIP);
    return;
  }
  jsvUnLock(jsIP);

// get, check and store gw
  JsVar *jsGW = jsvObjectGetChildIfExists(jsSettings, "gw");
  if (jsGW != NULL && !jsvIsString(jsGW)) {
      EXPECT_OPT_EXCEPTION(jsGW);
      jsvUnLock(jsGW);
      return ;
  }
  jsvGetString(jsGW, ipTmp, sizeof(ipTmp)-1);
  info.gw.addr = networkParseIPv4Address(ipTmp);
  if (info.gw.addr == 0) {
    jsExceptionHere(JSET_ERROR, "Not a valid Gateway address");
    jsvUnLock(jsGW);
    return;
  }
  jsvUnLock(jsGW);

// netmask setting
  JsVar *jsNM = jsvObjectGetChildIfExists(jsSettings, "netmask");
  if (jsNM != NULL && !jsvIsString(jsNM)) {
      EXPECT_OPT_EXCEPTION(jsNM);
      jsvUnLock(jsNM);
      return;
  }
  jsvGetString(jsNM, ipTmp, sizeof(ipTmp)-1);
  info.netmask.addr = networkParseIPv4Address(ipTmp);
  if (info.netmask.addr == 0) {
    jsExceptionHere(JSET_ERROR, "Not a valid Netmask");
    jsvUnLock(jsNM);
    return;
  }
  jsvUnLock(jsNM);
// set IP for station
  if (interface == WIFI_IF_STA) {
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_dhcpc_stop(netif);  // CLIENT DHCP for STA
    err = esp_netif_set_ip_info(netif, &info);
  }
// set IP for access point
  else {
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (netif != NULL) {
      esp_netif_dhcps_stop(netif);
      err = esp_netif_set_ip_info(netif, &info);
      esp_netif_dhcps_start(netif);
    }
  }
// Schedule callback
  if (jsvIsFunction(jsCallback)) {
    JsVar *params[1];
    params[0] = err ? jsvNewFromString("Failure") : jsvNewWithFlags(JSV_NULL);
    jsiQueueEvents(NULL, jsCallback, params, 1);
    jsvUnLock(params[0]);
  }
  else {
    jsExceptionHere(JSET_ERROR, "Callback is not a function");
  }
  return ;
};


void jswrap_wifi_setIP(JsVar *jsSettings, JsVar *jsCallback) {
  setIP(jsSettings, jsCallback, WIFI_IF_STA);
  return ;
}

void jswrap_wifi_setAPIP(JsVar *jsSettings, JsVar *jsCallback) {
  setIP(jsSettings, jsCallback, WIFI_IF_AP);
  return ;
}
