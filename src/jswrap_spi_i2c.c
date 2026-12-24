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
 * This file is designed to be parsed during the build process
 *
 * JavaScript SPI and I2C Functions
 * ----------------------------------------------------------------------------
 */
#include "jsspi.h"
#include "jsi2c.h"
#include "jswrap_spi_i2c.h"
#include "jsdevices.h"
#include "jsinteractive.h"
#include "jswrap_arraybuffer.h"

/*JSON{
  "type" : "class",
  "class" : "SPI"
}
This class allows use of the built-in SPI ports. Currently it is SPI master
only.
 */

/*JSON{
  "type" : "object",
  "name" : "SPI1",
  "instanceof" : "SPI",
  "#if" : "ESPR_SPI_COUNT>=1"
}
The first SPI port
 */
/*JSON{
  "type" : "object",
  "name" : "SPI2",
  "instanceof" : "SPI",
  "#if" : "ESPR_SPI_COUNT>=2"
}
The second SPI port
 */
/*JSON{
  "type" : "object",
  "name" : "SPI3",
  "instanceof" : "SPI",
  "#if" : "ESPR_SPI_COUNT>=3"
}
The third SPI port
 */

/*JSON{
  "type" : "constructor",
  "class" : "SPI",
  "name" : "SPI",
  "generate" : "jswrap_spi_constructor",
  "return" : ["JsVar","A SPI object"]
}
Create a software SPI port. This has limited functionality (no baud rate), but
it can work on any pins.

Use `SPI.setup` to configure this port.

```
var spi = new SPI(); // software SPI
spi.setup({ mosi: B5, miso: B4, sck: B3 });
var d = spi.send([1,2,3,4], B6); // send data, using B6 as chip select
```
 */
JsVar *jswrap_spi_constructor() {
  return jspNewObject(0,"SPI");
}


/*JSON{
  "type" : "method",
  "class" : "SPI",
  "name" : "setup",
  "generate" : "jswrap_spi_setup",
  "params" : [
    ["options","JsVar","An Object containing extra information on initialising the SPI port"]
  ]
}
Set up this SPI port as an SPI Master.

Options can contain the following (defaults are shown where relevant):

```
{
  sck:pin,
  miso:pin,
  mosi:pin,
  baud:integer=100000, // ignored on software SPI
  mode:integer=0, // between 0 and 3
  order:string='msb' // can be 'msb' or 'lsb'
  bits:8 // only available for software SPI
}
```

If `sck`,`miso` and `mosi` are left out, they will automatically be chosen.
However if one or more is specified then the unspecified pins will not be set
up.

You can find out which pins to use by looking at [your board's reference
page](/Reference#hardware) and searching for pins with the `SPI` marker. Some boards such as
those based on `nRF52` chips can have SPI on any pins, so don't have specific
markings.

The SPI `mode` is between 0 and 3 - see
https://en.wikipedia.org/wiki/Serial_Peripheral_Interface#Mode_numbers

On STM32F1-based parts, you cannot mix AF and non-AF pins (SPI pins are usually
grouped on the chip - and you can't mix pins from two groups). Espruino will not
warn you about this.
*/
void jswrap_spi_setup(
    JsVar *parent, //!< The variable that is the class instance of this function.
    JsVar *options //!< The options controlling SPI.
  ) {
  //
  // Design: The options variable is a JS Object which contains a series of settings.  These
  // settings are parsed by `jsspiPopulateSPIInfo` to populate a C structure of type
  // `JshSPIInfo`.
  //
  // The options are also hung off the class instance variable in a property symbolically called
  // DEVICE_OPTIONS_NAME ("_options").
  //
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);
  JshSPIInfo inf;

  if (!jsspiPopulateSPIInfo(&inf, options)) return;

  if (DEVICE_IS_SPI(device)) {
    jshSPISetup(device, &inf);
#ifdef LINUX
    if (jsvIsObject(options)) {
      jsvObjectSetChildAndUnLock(parent, "path", jsvObjectGetChildIfExists(options, "path"));
    }
#endif
  } else if (device == EV_NONE) {
    // software mode - at least configure pins properly
    if (inf.pinSCK != PIN_UNDEFINED)
      jshPinSetState(inf.pinSCK,  JSHPINSTATE_GPIO_OUT);
    if (inf.pinMISO != PIN_UNDEFINED)
      jshPinSetState(inf.pinMISO,  JSHPINSTATE_GPIO_IN);
    if (inf.pinMOSI != PIN_UNDEFINED)
      jshPinSetState(inf.pinMOSI,  JSHPINSTATE_GPIO_OUT);
  } else return;
  // Set up options, so we can initialise it on startup
  jsvObjectSetOrRemoveChild(parent, DEVICE_OPTIONS_NAME, options);
}


/*JSON{
  "type" : "method",
  "class" : "SPI",
  "name" : "send",
  "generate" : "jswrap_spi_send",
  "params" : [
    ["data","JsVar","The data to send - either an Integer, Array, String, or Object of the form `{data: ..., count:#}`"],
    ["nss_pin","pin","An nSS pin - this will be lowered before SPI output and raised afterwards (optional). There will be a small delay between when this is lowered and when sending starts, and also between sending finishing and it being raised."]
  ],
  "return" : ["JsVar","The data that was returned"]
}
Send data down SPI, and return the result. Sending an integer will return an
integer, a `String` will return a `String`, and anything else will return a
`Uint8Array`.

Sending multiple bytes in one call to send is preferable as they can then be
transmitted end to end. Using multiple calls to send() will result in
significantly slower transmission speeds.

For maximum speeds, please pass either Strings or Typed Arrays as arguments.
Note that you can even pass arrays of arrays, like `[1,[2,3,4],5]`

```
SPI1.setup({ mosi: B5, miso: B4, sck: B3 });
var d = SPI1.send([0x9F,0,0,0], B6); // send 4 bytes with B6 as chip select
// d is a Uint8Array of the 4 bytes received
SPI1.send(0x9F) // sending a number returns a number
```
 */
typedef struct {
  spi_sender spiSend;          //!< A function to be called to send SPI data.
  spi_sender_data spiSendData; //!< Control information on the nature of the SPI interface.
  int rxAmt;                   //!<
  int txAmt;                   //!<
  JsvArrayBufferIterator it;   //!< A buffer to hold the response data from MISO
} jswrap_spi_send_data;


/**
 * Send a single byte to the SPI device, used as callback.
 */
void jswrap_spi_send_cb(
    unsigned char *data, unsigned int len,
    jswrap_spi_send_data *callbackData
  ) {
  unsigned char *rx = alloca(len);
  // TODO: alloc check?
  callbackData->spiSend(data, rx, len, &callbackData->spiSendData);
  callbackData->txAmt += len;
  callbackData->rxAmt += len;
  while (len--) {
    jsvArrayBufferIteratorSetByteValue(&callbackData->it, *(rx++));
    jsvArrayBufferIteratorNext(&callbackData->it);
  }
}


/**
 * Send data through SPI.
 * The data can be in a variety of formats including:
 * * `numeric` - A single byte is transmitted.
 * * `string` - Each character in the string is transmitted.
 * * `iterable` - An iterable object is transmitted.
 * \return the Received bytes (MISO).  This is byte array.
 */
JsVar *jswrap_spi_send(
    JsVar *parent,  //!< A description of the SPI device to send data through.
    JsVar *srcdata, //!< The data to send through SPI.
    Pin    nss_pin  //!< The pin to toggle low then high (CS)
  ) {
  // Debug
  // jsiConsolePrintf("jswrap_spi_send called: parent=%j, srcdata=%j, nss_pin=%p\n", parent, srcdata, nss_pin);
  if (!jsvIsObject(parent)) return 0;
  IOEventFlags device = jsiGetDeviceFromClass(parent);

  jswrap_spi_send_data data;
  if (!jsspiGetSendFunction(parent, &data.spiSend, &data.spiSendData))
    return 0;

  JsVar *dst = 0;

  // we're sending and receiving
  if (DEVICE_IS_SPI(device)) jshSPISetReceive(device, true);

  // assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, false);

  // Now that we are setup, we can send the data.

  // Handle the data being a single byte value
  if (jsvIsNumeric(srcdata)) {
    unsigned char ch = (unsigned char)jsvGetInteger(srcdata);
    data.spiSend(&ch, &ch, 1, &data.spiSendData);
    dst = jsvNewFromInteger(ch);
  }
  // Handle the data being a string
  else if (jsvIsString(srcdata)) {
    dst = jsvNewFromEmptyString();
    unsigned char outdata[128];
    JsvStringIterator it;
    jsvStringIteratorNew(&it, srcdata, 0);
    while (jsvStringIteratorHasChar(&it) && !jspIsInterrupted()) {
      unsigned char *indata;
      unsigned int len;
      jsvStringIteratorGetPtrAndNext(&it,&indata,&len);
      while (len) {
        unsigned int l = (len>sizeof(outdata))?sizeof(outdata):len;
        data.spiSend(indata, outdata, l, &data.spiSendData);
        jsvAppendStringBuf(dst, (char*)outdata, l);
        len-=l;
        indata+=l;
      }
    }
    jsvStringIteratorFree(&it);
  } else {
    // Handle the data being an iterable.
    int nBytes = jsvIterateCallbackCount(srcdata);
    dst = jsvNewTypedArray(ARRAYBUFFERVIEW_UINT8, nBytes);
    if (dst) {
      data.rxAmt = data.txAmt = 0;
      jsvArrayBufferIteratorNew(&data.it, dst, 0);
      jsvIterateBufferCallback(srcdata, (jsvIterateBufferCallbackFn)jswrap_spi_send_cb, &data);
      jsvArrayBufferIteratorFree(&data.it);
    }
  }

  // de-assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, true);
  return dst;
}


typedef struct {
  spi_sender spiSend;          //!< A function to be called to send SPI data.
  spi_sender_data spiSendData; //!< Control information on the nature of the SPI interface.
} jswrap_spi_write_data;

void jswrap_spi_write_cb(
    unsigned char *data, unsigned int len,
    jswrap_spi_write_data *callbackData
  ) {
  callbackData->spiSend(data, NULL, len, &callbackData->spiSendData);
}

/*JSON{
  "type" : "method",
  "class" : "SPI",
  "name" : "write",
  "generate" : "jswrap_spi_write",
  "params" : [
    ["data","JsVarArray",["One or more items to write. May be ints, strings, arrays, or special objects (see `E.toUint8Array` for more info).","If the last argument is a pin, it is taken to be the NSS pin"]]
  ]
}
Write a character or array of characters to SPI - without reading the result
back.

For maximum speeds, please pass either Strings or Typed Arrays as arguments.

```
SPI1.setup({ mosi: B5, miso: B4, sck: B3 });
SPI1.write([1,2,3,4]); // write 4 bytes, ignoring the result
SPI1.write([1,2,3,4], B6); // the same, using B6 as chip select
```
 */
void jswrap_spi_write(
    JsVar *parent, //!<
    JsVar *args    //!<
  ) {
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);

  spi_sender spiSend;
  spi_sender_data spiSendData;
  if (!jsspiGetSendFunction(parent, &spiSend, &spiSendData))
    return;

  jswrap_spi_write_data spi_write_data;
  spi_write_data.spiSend = spiSend;
  spi_write_data.spiSendData = spiSendData;

  Pin nss_pin = PIN_UNDEFINED;
  // If the last value is a pin, use it as the NSS pin
  JsVarInt len = jsvGetArrayLength(args);
  if (len > 0) {
    JsVar *last = jsvGetArrayItem(args, len-1); // look at the last value
    if (jsvIsPin(last)) {
      nss_pin = jshGetPinFromVar(last);
      jsvUnLock(jsvArrayPop(args));
    }
    jsvUnLock(last);
  }

  // we're only sending (no receive)
  if (DEVICE_IS_SPI(device)) jshSPISetReceive(device, false);

  // assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, false);
  // Write data
  jsvIterateBufferCallback(args, (jsvIterateBufferCallbackFn)jswrap_spi_write_cb, &spi_write_data);
  // Wait until SPI send is finished, and flush data
  if (DEVICE_IS_SPI(device))
    jshSPIWait(device);
  // de-assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, true);
}

/*JSON{
  "type" : "method",
  "class" : "SPI",
  "name" : "send4bit",
  "generate" : "jswrap_spi_send4bit",
  "params" : [
    ["data","JsVar","The data to send - either an integer, array, or string"],
    ["bit0","int32","The 4 bits to send for a 0 (MSB first)"],
    ["bit1","int32","The 4 bits to send for a 1 (MSB first)"],
    ["nss_pin","pin","An nSS pin - this will be lowered before SPI output and raised afterwards (optional). There will be a small delay between when this is lowered and when sending starts, and also between sending finishing and it being raised."]
  ]
}
Send data down SPI, using 4 bits for each 'real' bit (MSB first). This can be
useful for faking one-wire style protocols

Sending multiple bytes in one call to send is preferable as they can then be
transmitted end to end. Using multiple calls to send() will result in
significantly slower transmission speeds.

**Note:** This is deprecated. The main use of this was neopixels on STM32, and for that `require("neopixel").write(B15, leds);` is much cleaner.

```
// each bit is sent as 4 bits: 0b0001 for a 0, 0b0011 for a 1
SPI1.send4bit([0xAA, 0x55], 0b0001, 0b0011);
```
 */
void jswrap_spi_send4bit(JsVar *parent, JsVar *srcdata, int bit0, int bit1, Pin nss_pin) {
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);
  if (!DEVICE_IS_SPI(device)) {
    jsExceptionHere(JSET_ERROR, "SPI.send4bit only works on hardware SPI");
    return;
  }

  jshSPISet16(device, true); // 16 bit output

  if (bit0==0 && bit1==0) {
    bit0 = 0x01;
    bit1 = 0x03;
  }
  bit0 = bit0 & 0x0F;
  bit1 = bit1 & 0x0F;

  if (!jshIsDeviceInitialised(device)) {
    JshSPIInfo inf;
    jshSPIInitInfo(&inf);
    jshSPISetup(device, &inf);
  }

  // we're just sending (no receive)
  jshSPISetReceive(device, false);
  // assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, false);

  // send data
  if (jsvIsNumeric(srcdata)) {
    jsspiSend4bit(device, (unsigned char)jsvGetInteger(srcdata), bit0, bit1);
  } else if (jsvIsIterable(srcdata)) {
    jshInterruptOff();
    JsvIterator it;
    jsvIteratorNew(&it, srcdata, JSIF_EVERY_ARRAY_ELEMENT);
    while (jsvIteratorHasElement(&it)) {
      unsigned char in = (unsigned char)jsvIteratorGetIntegerValue(&it);
      jsspiSend4bit(device, in, bit0, bit1);
      jsvIteratorNext(&it);
    }
    jsvIteratorFree(&it);
    jshInterruptOn();
  } else {
    jsExceptionHere(JSET_ERROR, "Variable type %t not suited to transmit operation", srcdata);
  }

  jshSPIWait(device); // wait until SPI send finished and clear the RX buffer

  // de-assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, true);
  jshSPISet16(device, false); // back to 8 bit
}

/*JSON{
  "type" : "method",
  "class" : "SPI",
  "name" : "send8bit",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_spi_send8bit",
  "params" : [
    ["data","JsVar","The data to send - either an integer, array, or string"],
    ["bit0","int32","The 8 bits to send for a 0 (MSB first)"],
    ["bit1","int32","The 8 bits to send for a 1 (MSB first)"],
    ["nss_pin","pin","An nSS pin - this will be lowered before SPI output and raised afterwards (optional). There will be a small delay between when this is lowered and when sending starts, and also between sending finishing and it being raised"]
  ]
}
Send data down SPI, using 8 bits for each 'real' bit (MSB first). This can be
useful for faking one-wire style protocols

Sending multiple bytes in one call to send is preferable as they can then be
transmitted end to end. Using multiple calls to send() will result in
significantly slower transmission speeds.

**Note:** This is deprecated. You can get a similar result using `tmp=new Uint8Array(data.length*8);E.mapInPlace(data,tmp,[bit0,bit1],1);spi.write(tmp);`

```
// each bit is sent as 8 bits: 0b00000011 for a 0, 0b00111111 for a 1
SPI1.send8bit([0xAA, 0x55], 0b00000011, 0b00111111);
```
 */
void jswrap_spi_send8bit(JsVar *parent, JsVar *srcdata, int bit0, int bit1, Pin nss_pin) {
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);
  if (!DEVICE_IS_SPI(device)) {
    jsExceptionHere(JSET_ERROR, "SPI.send8bit only works on hardware SPI");
    return;
  }
  jshSPISet16(device, true); // 16 bit output

  if (bit0==0 && bit1==0) {
    bit0 = 0x03;
    bit1 = 0x0F;
  }
  bit0 = bit0 & 0xFF;
  bit1 = bit1 & 0xFF;

  if (!jshIsDeviceInitialised(device)) {
    JshSPIInfo inf;
    jshSPIInitInfo(&inf);
    jshSPISetup(device, &inf);
  }

  // we're just sending (no receive)
  jshSPISetReceive(device, false);
  // assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, false);

  // send data
  if (jsvIsNumeric(srcdata)) {
    jsspiSend8bit(device, (unsigned char)jsvGetInteger(srcdata), bit0, bit1);
  } else if (jsvIsIterable(srcdata)) {
    jshInterruptOff();
    JsvIterator it;
    jsvIteratorNew(&it, srcdata, JSIF_EVERY_ARRAY_ELEMENT);
    while (jsvIteratorHasElement(&it)) {
      unsigned char in = (unsigned char)jsvIteratorGetIntegerValue(&it);
      jsspiSend8bit(device, in, bit0, bit1);
      jsvIteratorNext(&it);
    }
    jsvIteratorFree(&it);
    jshInterruptOn();
  } else {
    jsExceptionHere(JSET_ERROR, "Variable type %t not suited to transmit operation", srcdata);
  }

  jshSPIWait(device); // wait until SPI send finished and clear the RX buffer

  // de-assert NSS
  if (nss_pin!=PIN_UNDEFINED) jshPinOutput(nss_pin, true);
  jshSPISet16(device, false); // back to 8 bit
}

/*JSON{
  "type" : "class",
  "class" : "I2C"
}
This class allows use of the built-in I2C ports. Currently it allows I2C Master
mode only.

All addresses are in 7 bit format. If you have an 8 bit address then you need to
shift it one bit to the right.
 */
/*JSON{
  "type" : "constructor",
  "class" : "I2C",
  "name" : "I2C",
  "generate" : "jswrap_i2c_constructor",
  "return" : ["JsVar","An I2C object"]
}
Create a software I2C port. This has limited functionality (no baud rate), but
it can work on any pins.

Use `I2C.setup` to configure this port.

```
var i2c = new I2C(); // software I2C
i2c.setup({ scl: B6, sda: B7 });
var d = i2c.readFrom(0x52, 6); // read 6 bytes from address 0x52
```
 */
JsVar *jswrap_i2c_constructor() {
  return jspNewObject(0,"I2C");
}

/*JSON{
  "type" : "object",
  "name" : "I2C1",
  "instanceof" : "I2C",
  "#if" : "ESPR_I2C_COUNT>=1"
}
The first I2C port
 */
/*JSON{
  "type" : "object",
  "name" : "I2C2",
  "instanceof" : "I2C",
  "#if" : "ESPR_I2C_COUNT>=2"
}
The second I2C port
 */
/*JSON{
  "type" : "object",
  "name" : "I2C3",
  "instanceof" : "I2C",
  "#if" : "ESPR_I2C_COUNT>=3"
}
The third I2C port
 */



/*JSON{
  "type" : "method",
  "class" : "I2C",
  "name" : "setup",
  "generate" : "jswrap_i2c_setup",
  "params" : [
    ["options","JsVar",["[optional] A structure containing extra information on initialising the I2C port","```{scl:pin, sda:pin, bitrate:100000}```","You can find out which pins to use by looking at [your board's reference page](/Reference#hardware) and searching for pins with the `I2C` marker. Note that 400kHz is the maximum bitrate for most parts."]]
  ]
}
Set up this I2C port

If not specified in options, the default pins are used (usually the lowest
numbered pins on the lowest port that supports this peripheral)

```
I2C1.setup({ scl: B6, sda: B7, bitrate: 400000 });
var mag = require("MAG3110").connect(I2C1);
```
 */
void jswrap_i2c_setup(JsVar *parent, JsVar *options) {
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);
  JshI2CInfo inf;
  if (jsi2cPopulateI2CInfo(&inf, options)) {
    if (DEVICE_IS_I2C(device)) {
#ifdef I2C_SLAVE
      if (inf.slaveAddr>=0) {
        jsvObjectSetChildAndUnLock(parent, "buffer", jsvNewTypedArray(ARRAYBUFFERVIEW_UINT8, 64));
      }
#endif
      jshI2CSetup(device, &inf);
    } else if (device == EV_NONE) {
#ifdef I2C_SLAVE
      if (inf.slaveAddr>=0) {
        jsExceptionHere(JSET_ERROR, "I2C Slave not implemented on software I2C");
      }
#endif
#ifndef SAVE_ON_FLASH
      // software mode - at least configure pins properly
      if (inf.pinSCL != PIN_UNDEFINED) {
        jshPinSetValue(inf.pinSCL, 1);
        jshPinSetState(inf.pinSCL,  JSHPINSTATE_GPIO_OUT_OPENDRAIN_PULLUP);
      }
      if (inf.pinSDA != PIN_UNDEFINED) {
        jshPinSetValue(inf.pinSDA, 1);
        jshPinSetState(inf.pinSDA,  JSHPINSTATE_GPIO_OUT_OPENDRAIN_PULLUP);
      }
#endif
    }
    // Set up options, so we can initialise it on startup
    jsvObjectSetOrRemoveChild(parent, DEVICE_OPTIONS_NAME, options);
  }
}


static NO_INLINE int i2c_get_address(JsVar *address, bool *sendStop) {
  *sendStop = true;
  if (jsvIsObject(address)) {
    JsVar *stopVar = jsvObjectGetChildIfExists(address, "stop");
    if (stopVar) *sendStop = jsvGetBoolAndUnLock(stopVar);
    return jsvObjectGetIntegerChild(address, "address");
  } else
    return jsvGetInteger(address);
}


/*JSON{
  "type" : "method",
  "class" : "I2C",
  "name" : "writeTo",
  "generate" : "jswrap_i2c_writeTo",
  "params" : [
    ["address","JsVar","The 7 bit address of the device to transmit to, or an object of the form `{address:12, stop:false}` to send this data without a STOP signal."],
    ["data","JsVarArray","One or more items to write. May be ints, strings, arrays, or special objects (see `E.toUint8Array` for more info)."]
  ]
}
Transmit to the slave device with the given address. This is like Arduino's
beginTransmission, write, and endTransmission rolled up into one.

```
I2C1.setup({ scl: B6, sda: B7 });
I2C1.writeTo(0x52, 0); // write a single byte (0) to address 0x52
I2C1.writeTo(0x52, [0x10, 0xFF]); // write two bytes
```
 */
void _jswrap_i2c_writeTo(JsVar *parent, IOEventFlags device, int address, bool sendStop, int dataLen, unsigned char *dataPtr) {
  if (DEVICE_IS_I2C(device)) {
    jshI2CWrite(device, (unsigned char)address, (int)dataLen, (unsigned char*)dataPtr, sendStop);
  } else if (device == EV_NONE) {
#ifndef SAVE_ON_FLASH
    // software
    JshI2CInfo inf;
    JsVar *options = jsvObjectGetChildIfExists(parent, DEVICE_OPTIONS_NAME);
    if (jsi2cPopulateI2CInfo(&inf, options)) {
      inf.started = jsvObjectGetBoolChild(parent, "started");
      jsi2cWrite(&inf, (unsigned char)address, (int)dataLen, (unsigned char*)dataPtr, sendStop);
    }
    jsvObjectSetBoolChild(parent, "started", inf.started);
    jsvUnLock(options);
#endif
  }
}
void jswrap_i2c_writeTo(JsVar *parent, JsVar *addressVar, JsVar *args) {
  if (!jsvIsObject(parent)) return;
  IOEventFlags device = jsiGetDeviceFromClass(parent);

  bool sendStop = true;
  int address = i2c_get_address(addressVar, &sendStop);
  JSV_GET_AS_CHAR_ARRAY( dataPtr, dataLen, args);
  if (dataPtr && dataLen)
    _jswrap_i2c_writeTo(parent, device, address, sendStop, (int)dataLen, (unsigned char*)dataPtr);
}

/*JSON{
  "type" : "method",
  "class" : "I2C",
  "name" : "readFrom",
  "generate" : "jswrap_i2c_readFrom",
  "params" : [
    ["address","JsVar","The 7 bit address of the device to request bytes from, or an object of the form `{address:12, stop:false}` to send this data without a STOP signal."],
    ["quantity","int32","The number of bytes to request"]
  ],
  "return" : ["JsVar","The data that was returned - as a `Uint8Array`"],
  "return_object" : "Uint8Array"
}
Request bytes from the given slave device, and return them as a `Uint8Array`
(packed array of bytes). This is like using Arduino Wire's requestFrom,
available and read functions. Sends a STOP unless `{address:X, stop:false}` is used.

```
I2C1.setup({ scl: B6, sda: B7 });
// write the register address without a STOP, then read 2 bytes from it
I2C1.writeTo({ address: 0x52, stop: false }, 0x0F);
var d = I2C1.readFrom(0x52, 2); // returns a Uint8Array
```
 */
JsVar *_jswrap_i2c_readFrom(JsVar *parent, IOEventFlags device, int address,  bool sendStop, int nBytes) {

  if (nBytes<=0)
    return 0;
  if ((unsigned int)nBytes+256 > jsuGetFreeStack()) {
    jsExceptionHere(JSET_ERROR, "Not enough stack memory for data");
    return 0;
  }
  unsigned char *buf = (unsigned char *)alloca((size_t)nBytes);

  if (DEVICE_IS_I2C(device)) {
    jshI2CRead(device, (unsigned char)address, nBytes, buf, sendStop);
  } else if (device == EV_NONE) {
#ifndef SAVE_ON_FLASH
    // software
    JshI2CInfo inf;
    JsVar *options = jsvObjectGetChildIfExists(parent, DEVICE_OPTIONS_NAME);
    if (jsi2cPopulateI2CInfo(&inf, options)) {
      inf.started = jsvObjectGetBoolChild(parent, "started");
      jsi2cRead(&inf, (unsigned char)address, nBytes, buf, sendStop);
    }
    jsvObjectSetBoolChild(parent, "started", inf.started);
    jsvUnLock(options);
#endif
  } else return 0;

  JsVar *array = jsvNewTypedArray(ARRAYBUFFERVIEW_UINT8, nBytes);
  if (array) {
    JsvArrayBufferIterator it;
    jsvArrayBufferIteratorNew(&it, array, 0);
    unsigned int i;
    for (i=0;i<(unsigned)nBytes;i++) {
      jsvArrayBufferIteratorSetByteValue(&it, (char)buf[i]);
      jsvArrayBufferIteratorNext(&it);
    }
    jsvArrayBufferIteratorFree(&it);
  }
  return array;
}
JsVar *jswrap_i2c_readFrom(JsVar *parent, JsVar *addressVar, int nBytes) {
  if (!jsvIsObject(parent)) return 0;
  IOEventFlags device = jsiGetDeviceFromClass(parent);

  bool sendStop = true;
  int address = i2c_get_address(addressVar, &sendStop);
  return _jswrap_i2c_readFrom(parent, device, address, sendStop, nBytes);
}


/*JSON{
  "type" : "method",
  "class" : "I2C",
  "name" : "readReg",
  "generate" : "jswrap_i2c_readReg",
  "params" : [
    ["address","int","The 7 bit address of the device to request bytes from"],
    ["reg","int","The register on the device to read bytes from"],
    ["quantity","int","The number of bytes to request"]
  ],
  "return" : ["JsVar","The data that was returned - as a `Uint8Array`"],
  "return_object" : "Uint8Array"
}
Request bytes from a register on the given I2C slave device, and return them as a `Uint8Array`
(packed array of bytes).

This is the same as calling `I2C.writeTo` and `I2C.readFrom`:

```
I2C.readReg = function(address, reg, quantity) {
  this.writeTo({address:address, stop:false}, reg);
  return this.readFrom(address, quantity);
};
```
 */
JsVar *jswrap_i2c_readReg(JsVar *parent, int address, int reg, int nBytes) {
  if (!jsvIsObject(parent)) return 0;
  IOEventFlags device = jsiGetDeviceFromClass(parent);
  unsigned char i2cReg = (unsigned char)reg;
  _jswrap_i2c_writeTo(parent, device, address, false /* Don't send STOP */, 1, &i2cReg);
  return _jswrap_i2c_readFrom(parent, device, address, true /* Send STOP after reading */, nBytes);
}
