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
 * JavaScript methods for ArrayBuffers
 * ----------------------------------------------------------------------------
 */
#include "jswrap_arraybuffer.h"
#include "jswrap_array.h"
#include "jsparse.h"
#include "jsnative.h"
#include "jsinteractive.h"

/*TYPESCRIPT
interface ArrayLike<T> {
  readonly length: number;
  readonly [n: number]: T;
}
*/

/*JSON{
  "type" : "class",
  "class" : "ArrayBuffer",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_ARRAYBUFFER",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for array buffers.

If you want to access arrays of differing types of data you may also find
`DataView` useful.
 */

/*JSON{
  "type" : "class",
  "class" : "ArrayBufferView",
  "typescript" : "ArrayBufferView<T = ArrayBuffer>"
}
This is the built-in JavaScript class that is the prototype for:

* [Uint8Array](/Reference#Uint8Array)
* [UintClamped8Array](/Reference#UintClamped8Array)
* [Int8Array](/Reference#Int8Array)
* [Uint16Array](/Reference#Uint16Array)
* [Int16Array](/Reference#Int16Array)
* [Uint24Array](/Reference#Uint24Array) (Espruino-specific - not standard JS)
* [Uint32Array](/Reference#Uint32Array)
* [Int32Array](/Reference#Int32Array)
* [Float32Array](/Reference#Float32Array)
* [Float64Array](/Reference#Float64Array)

If you want to access arrays of differing types of data you may also find
`DataView` useful.
*/

/*JSON{
  "type" : "class",
  "class" : "Uint8Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_UINT8",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 8 bit unsigned
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Uint8ClampedArray",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==(ARRAYBUFFERVIEW_UINT8|ARRAYBUFFERVIEW_CLAMPED)",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 8 bit unsigned
integers that are automatically clamped to the range 0 to 255.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Int8Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_INT8",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 8 bit signed
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Uint16Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_UINT16",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 16 bit unsigned
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Int16Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_INT16",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 16 bit signed
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Uint24Array",
  "ifndef" : "SAVE_ON_FLASH",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_UINT24",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 24 bit unsigned
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Uint32Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_UINT32",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 32 bit unsigned
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Int32Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_INT32",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 32 bit signed
integers.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Float32Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_FLOAT32",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 32 bit floating point
values.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */
/*JSON{
  "type" : "class",
  "class" : "Float64Array",
  "prototype" : "ArrayBufferView",
  "check" : "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type==ARRAYBUFFERVIEW_FLOAT64",
  "not_real_object" : "Don't treat this as a real object - it's handled differently internally"
}
This is the built-in JavaScript class for a typed array of 64 bit floating point
values.

Instantiate this in order to efficiently store arrays of data (Espruino's normal
arrays store data in a map, which is inefficient for non-sparse arrays).

Arrays of this type include all the methods from
[ArrayBufferView](/Reference#ArrayBufferView)
 */


/*JSON{
  "type" : "constructor",
  "class" : "ArrayBuffer",
  "name" : "ArrayBuffer",
  "generate" : "jswrap_arraybuffer_constructor",
  "params" : [
    ["byteLength","int","The length in Bytes"]
  ],
  "return" : ["JsVar","An ArrayBuffer object"],
  "typescript" : "new(byteLength: number): ArrayBuffer;"
}
Create an Array Buffer object

```
var buf = new ArrayBuffer(4);
var bytes = new Uint8Array(buf);
var words = new Uint16Array(buf); // both views share the same memory
words[0] = 0x1234;
bytes // returns new Uint8Array([0x34,0x12,0,0])
```
 */
JsVar *jswrap_arraybuffer_constructor(JsVarInt byteLength) {
  if (byteLength < 0) {
    jsExceptionHere(JSET_ERROR, "Invalid length for ArrayBuffer");
    return 0;
  }
  if (byteLength > JSV_ARRAYBUFFER_MAX_LENGTH) {
    jsExceptionHere(JSET_ERROR, "ArrayBuffer too long");
    return 0;
  }
  // try and use a flat string - which will be faster
  JsVar *arrData = 0;
  /* if the bytes could fit into 1 or 2 normal string blocks, do that.
   * It's faster to allocate and can use less memory (if it fits into one block) */
  if (byteLength > JSV_FLAT_STRING_BREAK_EVEN)
    arrData = jsvNewFlatStringOfLength((unsigned int)byteLength);
  // if we haven't found one, spread it out
  if (!arrData)
    arrData = jsvNewStringOfLength((unsigned int)byteLength, NULL);
  if (!arrData) return 0;
  JsVar *v = jsvNewArrayBufferFromString(arrData, (unsigned int)byteLength);
  jsvUnLock(arrData);
  return v;
}

/*JSON{
  "type" : "property",
  "class" : "ArrayBuffer",
  "name" : "byteLength",
  "generate_full" : "(JsVarInt)(parent->varData.arraybuffer.length)",
  "return" : ["int","The Length in bytes"]
}
The length, in bytes, of the `ArrayBuffer`

```
new ArrayBuffer(8).byteLength // returns 8
```
 */


/*
 * Potential invocations:
 * Uint8Array Uint8Array(unsigned long length);
 * Uint8Array Uint8Array(TypedArray array);
 * Uint8Array Uint8Array(sequence<type> array);
 * Uint8Array Uint8Array(ArrayBuffer buffer, optional unsigned long byteOffset, optional unsigned long length);
 */

/*JSON{
  "type" : "constructor",
  "class" : "Uint8Array",
  "name" : "Uint8Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_UINT8, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Uint8Array;",
    "new(array: ArrayLike<number>): Uint8Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Uint8Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Uint8Array(3) // returns new Uint8Array([0,0,0])
new Uint8Array([1,2,300]) // returns new Uint8Array([1,2,44]) - values wrap
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Uint8ClampedArray",
  "name" : "Uint8ClampedArray",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_UINT8|ARRAYBUFFERVIEW_CLAMPED, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Uint8ClampedArray;",
    "new(array: ArrayLike<number>): Uint8ClampedArray;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Uint8ClampedArray;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

Clamped arrays clamp their values to the allowed range, rather than 'wrapping'.
e.g. after `a[0]=12345;`, `a[0]==255`.

```
new Uint8ClampedArray([-5,100,300]) // returns new Uint8ClampedArray([0,100,255])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Int8Array",
  "name" : "Int8Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_INT8, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Int8Array;",
    "new(array: ArrayLike<number>): Int8Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Int8Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Int8Array([127,128,-1]) // returns new Int8Array([127,-128,-1])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Uint16Array",
  "name" : "Uint16Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_UINT16, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Uint16Array;",
    "new(array: ArrayLike<number>): Uint16Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Uint16Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Uint16Array(2).byteLength // returns 4
new Uint16Array([1,65535,65536]) // returns new Uint16Array([1,65535,0])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Int16Array",
  "name" : "Int16Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_INT16, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Int16Array;",
    "new(array: ArrayLike<number>): Int16Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Int16Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Int16Array(2).byteLength // returns 4
new Int16Array([1,32767,32768]) // returns new Int16Array([1,32767,-32768])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Uint24Array",
  "name" : "Uint24Array",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_UINT24, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Uint24Array;",
    "new(array: ArrayLike<number>): Uint24Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Uint24Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
var a = new Uint24Array([0xFFFFFF, 0x1000000]);
a // returns new Uint24Array([16777215,0])
a.byteLength // returns 6
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Uint32Array",
  "name" : "Uint32Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_UINT32, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Uint32Array;",
    "new(array: ArrayLike<number>): Uint32Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Uint32Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Uint32Array(2).byteLength // returns 8
new Uint32Array([1,-1]) // returns new Uint32Array([1,4294967295])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Int32Array",
  "name" : "Int32Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_INT32, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Int32Array;",
    "new(array: ArrayLike<number>): Int32Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Int32Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Int32Array(2).byteLength // returns 8
new Int32Array([1,0xFFFFFFFF]) // returns new Int32Array([1,-1])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Float32Array",
  "name" : "Float32Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_FLOAT32, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`)"],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Float32Array;",
    "new(array: ArrayLike<number>): Float32Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Float32Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Float32Array(2).byteLength // returns 8
new Float32Array([1.5,0.1]) // returns new Float32Array([1.5,0.10000000149])
```
 */
/*JSON{
  "type" : "constructor",
  "class" : "Float64Array",
  "name" : "Float64Array",
  "generate_full" : "jswrap_typedarray_constructor(ARRAYBUFFERVIEW_FLOAT64, arr, byteOffset, length)",
  "params" : [
    ["arr","JsVar","The array or typed array to base this off, or an integer which is the array length"],
    ["byteOffset","int","The byte offset in the ArrayBuffer  (ONLY IF the first argument was an `ArrayBuffer`). Maximum 65535. "],
    ["length","int","The length (ONLY IF the first argument was an `ArrayBuffer`)"]
  ],
  "return" : ["JsVar","A typed array"],
  "return_object" : "ArrayBufferView",
  "typescript" : [
    "new(length: number): Float64Array;",
    "new(array: ArrayLike<number>): Float64Array;",
    "new(buffer: ArrayBuffer, byteOffset?: number, length?: number): Float64Array;"
  ]
}
Create a typed array based on the given input. Either an existing `ArrayBuffer`,
an Integer as a Length, or a simple array. If an `ArrayBufferView` (e.g.
`Uint8Array` rather than `ArrayBuffer`) is given, it will be completely copied
rather than referenced.

```
new Float64Array(2).byteLength // returns 16
new Float64Array([1.5,0.1]) // returns new Float64Array([1.5,0.1])
```
 */

JsVar *jswrap_typedarray_constructor(JsVarDataArrayBufferViewType type, JsVar *arr, JsVarInt byteOffset, JsVarInt length) {
  JsVar *arrayBuffer = 0;
  // Only allow use of byteOffset/length if we're passing an ArrayBuffer - NOT A VIEW.
  bool copyData = false;
  if (byteOffset < 0 || byteOffset > 65535) {
    jsExceptionHere(JSET_ERROR, "byteOffset too large (or negative)");
    return 0;
  }
  if (jsvIsArrayBuffer(arr) && arr->varData.arraybuffer.type==ARRAYBUFFERVIEW_ARRAYBUFFER) {
    arrayBuffer = jsvLockAgain(arr);
  } else if (jsvIsNumeric(arr)) {
    length = jsvGetInteger(arr);
    byteOffset = 0;
    arrayBuffer = jswrap_arraybuffer_constructor((int)JSV_ARRAYBUFFER_GET_SIZE(type)*length);
  } else if (jsvIsArray(arr) || jsvIsArrayBuffer(arr)) {
    length = (JsVarInt)jsvGetLength(arr);
    byteOffset = 0;
    arrayBuffer = jswrap_arraybuffer_constructor((int)JSV_ARRAYBUFFER_GET_SIZE(type)*length);
    copyData = true; // so later on we'll populate this
  } // else what?
  if (!arrayBuffer) {
    jsExceptionExpecting(JSET_TYPEERROR, "Array or Number", arr);
    return 0;
  }
  if (length==0) {
    length = ((JsVarInt)jsvGetArrayBufferLength(arrayBuffer)-byteOffset) / (JsVarInt)JSV_ARRAYBUFFER_GET_SIZE(type);
    if (length<0) length=0;
  }
  JsVar *typedArr = jsvNewWithFlags(JSV_ARRAYBUFFER);
  if (typedArr) {
    typedArr->varData.arraybuffer.type = type;
    typedArr->varData.arraybuffer.byteOffset = (unsigned short)byteOffset;
    typedArr->varData.arraybuffer.length = (JsVarArrayBufferLength)length;
    jsvSetFirstChild(typedArr, jsvGetRef(jsvRef(arrayBuffer)));

    if (copyData) {
      // if we were given an array, populate this ArrayBuffer
      JsvIterator it;
      jsvIteratorNew(&it, arr, JSIF_DEFINED_ARRAY_ElEMENTS);
      while (jsvIteratorHasElement(&it)) {
        JsVar *idx = jsvIteratorGetKey(&it);
        if (jsvIsInt(idx)) {
          JsVar *val = jsvIteratorGetValue(&it);
          // TODO: This is horrible! We need to try and iterate properly...
          jsvArrayBufferSet(typedArr, (size_t)jsvGetInteger(idx), val);
          jsvUnLock(val);
        }
        jsvUnLock(idx);
        jsvIteratorNext(&it);
      }
      jsvIteratorFree(&it);
    }
  }
  jsvUnLock(arrayBuffer);
  return typedArr;
}


/*JSON{
  "type" : "property",
  "class" : "ArrayBufferView",
  "name" : "buffer",
  "generate_full" : "jsvLock(jsvGetFirstChild(parent))",
  "return" : ["JsVar","An ArrayBuffer object"],
  "return_object" : "ArrayBuffer",
  "typescript" : "readonly buffer: T;"
}
The buffer this view references

```
var a = new Uint16Array([0x1234]);
new Uint8Array(a.buffer) // returns new Uint8Array([0x34,0x12])
```
 */
/*JSON{
  "type" : "property",
  "class" : "ArrayBufferView",
  "name" : "byteLength",
  "generate_full" : "(JsVarInt)(parent->varData.arraybuffer.length * JSV_ARRAYBUFFER_GET_SIZE(parent->varData.arraybuffer.type))",
  "return" : ["int","The Length"],
  "typescript" : "readonly byteLength: number;"
}
The length, in bytes, of the `ArrayBufferView`

```
new Uint16Array(3).byteLength // returns 6
```
 */
/*JSON{
  "type" : "property",
  "class" : "ArrayBufferView",
  "name" : "byteOffset",
  "generate_full" : "parent->varData.arraybuffer.byteOffset",
  "return" : ["int","The byte Offset"],
  "typescript" : "readonly byteOffset: number;"
}
The offset, in bytes, to the first byte of the view within the backing
`ArrayBuffer`

```
new Uint8Array([1,2,3,4]).subarray(1).byteOffset // returns 1
```
 */

/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "set",
  "generate" : "jswrap_arraybufferview_set",
  "params" : [
    ["arr","JsVar","Floating point index to access"],
    ["offset","int32","[optional] The offset in this array at which to write the values"]
  ],
  "typescript" : "set(arr: ArrayLike<number>, offset: number): void"
}
Copy the contents of `array` into this one, mapping `this[x+offset]=array[x];`

```
var a = new Uint8Array(6);
a.set([1,2,3]);
a.set([9,9], 4);
a // returns new Uint8Array([1,2,3,0,9,9])
```
 */
void jswrap_arraybufferview_set(JsVar *parent, JsVar *arr, int offset) {
  if (!(jsvIsString(arr) || jsvIsArray(arr) || jsvIsArrayBuffer(arr))) {
    jsExceptionHere(JSET_ERROR, "First argument must be Array, not %t", arr);
    return;
  }
  // Copy with the case where we copy from one arraybuffer to another but they use the
  // same data. If we copy forward (e.g. `a.set(a.subarray(),1)`) then we
  // end up duplicating the same data, so we must copy in reverse.
  if (jsvIsArrayBuffer(parent) && jsvIsArrayBuffer(arr)) {
    JsVar *sa = jsvGetArrayBufferBackingString(parent, NULL);
    JsVar *sb = jsvGetArrayBufferBackingString(arr, NULL);
    bool setBackwards = sa == sb && arr->varData.arraybuffer.byteOffset <=
        parent->varData.arraybuffer.byteOffset + offset*(int)JSV_ARRAYBUFFER_GET_SIZE(parent->varData.arraybuffer.type);
    jsvUnLock2(sa,sb);
    if (setBackwards) {
      int len = (int)jsvGetArrayBufferLength(arr);
      for (int i=len-1;i>=0;i--) {
        JsVar *v  = jsvArrayBufferGet(arr, (size_t)i);
        jsvArrayBufferSet(parent, (size_t)(offset+i), v);
        jsvUnLock(v);
      }
      return;
    }
  }

  // Do normal, fast copy
  JsvIterator itsrc;
  jsvIteratorNew(&itsrc, arr, JSIF_EVERY_ARRAY_ELEMENT);
  JsvArrayBufferIterator itdst;
  jsvArrayBufferIteratorNew(&itdst, parent, (size_t)offset);

  bool useInts = !JSV_ARRAYBUFFER_IS_FLOAT(itdst.type) || jsvIsString(arr);
  while (jsvIteratorHasElement(&itsrc) && jsvArrayBufferIteratorHasElement(&itdst)) {
    if (useInts) {
      jsvArrayBufferIteratorSetIntegerValue(&itdst, jsvIteratorGetIntegerValue(&itsrc));
    } else {
      JsVar *value = jsvIteratorGetValue(&itsrc);
      jsvArrayBufferIteratorSetValue(&itdst, value, false/*little endian*/);
      jsvUnLock(value);
    }
    jsvArrayBufferIteratorNext(&itdst);
    jsvIteratorNext(&itsrc);
  }
  jsvArrayBufferIteratorFree(&itdst);
  jsvIteratorFree(&itsrc);
}


// 'special' ArrayBufferView.map as it needs to return an ArrayBuffer
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "map",
  "generate" : "jswrap_arraybufferview_map",
  "params" : [
    ["function","JsVar","Function used to map one item to another"],
    ["thisArg","JsVar","[optional] If specified, the function is called with 'this' set to thisArg"]
  ],
  "return" : ["JsVar","An array containing the results"],
  "return_object" : "ArrayBufferView",
  "typescript" : "map(callbackfn: (value: number, index: number, array: T) => number, thisArg?: any): T;"
}
Return an array which is made from the following: ```A.map(function) =
[function(A[0]), function(A[1]), ...]```

 **Note:** This returns an `ArrayBuffer` of the same type it was called on. To
 get an `Array`, use `Array.map`, e.g. `[].map.call(myArray, x=>x+1)`
 */
JsVar *jswrap_arraybufferview_map(JsVar *parent, JsVar *funcVar, JsVar *thisVar) {
  if (!jsvIsArrayBuffer(parent)) {
    jsExceptionHere(JSET_ERROR, "Can only be called on an ArrayBufferView");
    return 0;
  }
  if (!jsvIsFunction(funcVar)) {
    jsExceptionHere(JSET_ERROR, "First argument must be a function");
    return 0;
  }
  if (!jsvIsUndefined(thisVar) && !jsvIsObject(thisVar)) {
    jsExceptionHere(JSET_ERROR, "Second argument must be Object or undefined");
    return 0;
  }

  // create ArrayBuffer result
  JsVarDataArrayBufferViewType arrayBufferType = parent->varData.arraybuffer.type;
  JsVar *array = jsvNewTypedArray(arrayBufferType, (JsVarInt)jsvGetArrayBufferLength(parent));
  if (!array) return 0;

  // now iterate
  JsvIterator it; // TODO: if we really are limited to ArrayBuffers, this could be an ArrayBufferIterator.
  jsvIteratorNew(&it, parent, JSIF_EVERY_ARRAY_ELEMENT);
  JsvArrayBufferIterator itdst;
  jsvArrayBufferIteratorNew(&itdst, array, 0);

  while (jsvIteratorHasElement(&it)) {
    JsVar *index = jsvIteratorGetKey(&it);
    if (jsvIsInt(index)) {
      JsVarInt idxValue = jsvGetInteger(index);

      JsVar *args[3], *mapped;
      args[0] = jsvIteratorGetValue(&it);
      args[1] = jsvNewFromInteger(idxValue); // child is a variable name, create a new variable for the index
      args[2] = parent;
      mapped = jspeFunctionCall(funcVar, 0, thisVar, false, 3, args);
      jsvUnLockMany(2,args);
      if (mapped) {
        jsvArrayBufferIteratorSetValue(&itdst, mapped, false/*little endian*/);
        jsvUnLock(mapped);
      }
    }
    jsvUnLock(index);
    jsvIteratorNext(&it);
    jsvArrayBufferIteratorNext(&itdst);
  }
  jsvIteratorFree(&it);
  jsvArrayBufferIteratorFree(&itdst);

  return array;
}

/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "subarray",
    "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_arraybufferview_subarray",
  "params" : [
    ["begin","int","Element to begin at, inclusive. If negative, this is from the end of the array. The entire array is included if this isn't specified"],
    ["end","JsVar","Element to end at, exclusive. If negative, it is relative to the end of the array. If not specified the whole array is included"]
  ],
  "return" : ["JsVar","An `ArrayBufferView` of the same type as this one, referencing the same data"],
  "return_object" : "ArrayBufferView",
  "typescript" : "subarray(begin?: number, end?: number): T;"
}
Returns a smaller part of this array which references the same data (it doesn't
copy it).

```
var a = new Uint8Array([1,2,3,4,5]);
var s = a.subarray(1,3);
s // returns new Uint8Array([2,3])
s[0] = 99; // subarray shares memory with the original array
a // returns new Uint8Array([1,99,3,4,5])
```
 */
JsVar *jswrap_arraybufferview_subarray(JsVar *parent, JsVarInt begin, JsVar *endVar) {
  if (!jsvIsArrayBuffer(parent)) {
    jsExceptionHere(JSET_ERROR, "ArrayBufferView.subarray can only be called on an ArrayBufferView");
    return 0;
  }
  JsVarInt end = jsvGetInteger(endVar);
  if (!jsvIsNumeric(endVar)) {
    end = (JsVarInt)jsvGetArrayBufferLength(parent);
  }
  if (begin < 0)
    begin += (JsVarInt)jsvGetArrayBufferLength(parent);
  if (end < 0)
    end += (JsVarInt)jsvGetArrayBufferLength(parent);
  if (end < 0) end = 0; // far too low
  if (begin > end) { // wrong order, return 0 length
    begin = 0;
    end  = 0;
  }
  JsVarDataArrayBufferViewType arrayBufferType = parent->varData.arraybuffer.type;

  if (begin == end)
    return jsvNewTypedArray(arrayBufferType, 0);
  JsVar *arrayBuffer = jsvLock(jsvGetFirstChild(parent));
  JsVar *result = jswrap_typedarray_constructor(
      arrayBufferType, arrayBuffer,
      parent->varData.arraybuffer.byteOffset + begin * (JsVarInt)JSV_ARRAYBUFFER_GET_SIZE(arrayBufferType),
      end-begin);
  jsvUnLock(arrayBuffer);
  return result;
}


// -----------------------------------------------------------------------------------------------------
//                                                                      Steal Array's methods for this
// -----------------------------------------------------------------------------------------------------

/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "indexOf",
  "generate" : "jswrap_arraybufferview_indexOf",
  "params" : [
    ["value","JsVar","The value to check for"],
    ["startIndex","int","[optional] the index to search from, or 0 if not specified"]
  ],
  "return" : ["JsVar","the index of the value in the array, or -1"],
  "typescript" : "indexOf(value: number, startIndex?: number): number;"
}
Return the index of the value in the array, or `-1`

```
new Uint8Array([5,3,8]).indexOf(8) // returns 2
```
 */
JsVar *jswrap_arraybufferview_indexOf(JsVar *array, JsVar *valueVar, JsVarInt startIdx) {
#ifndef SAVE_ON_FLASH
  if (!jsvIsArrayBuffer(array)) return 0;
  if (!JSV_ARRAYBUFFER_IS_FLOAT(array->varData.arraybuffer.type)) {
    // fast path for integer-based arraybuffers
    JsVarInt value = jsvGetInteger(valueVar);
    JsvArrayBufferIterator it;
    jsvArrayBufferIteratorNew(&it, array, startIdx);
    while (jsvArrayBufferIteratorHasElement(&it)) {
      JsVarInt v = jsvArrayBufferIteratorGetIntegerValue(&it);
      if (v == value) {
        JsVar *r = jsvArrayBufferIteratorGetIndex(&it);
        jsvArrayBufferIteratorFree(&it);
        return r;
      }
      jsvArrayBufferIteratorNext(&it);
    }
    jsvArrayBufferIteratorFree(&it);
  }
#endif
  return jswrap_array_indexOf(array, valueVar, startIdx);
}
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "includes",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_includes",
  "params" : [
    ["value","JsVar","The value to check for"],
    ["startIndex","int","[optional] the index to search from, or 0 if not specified"]
  ],
  "return" : ["bool","`true` if the array includes the value, `false` otherwise"],
  "typescript" : "includes(value: number, startIndex?: number): boolean;"
}
Return `true` if the array includes the value, `false` otherwise

```
new Uint8Array([5,3,8]).includes(3) // returns true
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "join",
  "generate" : "jswrap_array_join",
  "params" : [
    ["separator","JsVar","The separator"]
  ],
  "return" : ["JsVar","A String representing the Joined array"],
  "typescript" : "join(separator?: string): string;"
}
Join all elements of this array together into one string, using 'separator'
between them. e.g. ```[1,2,3].join(' ')=='1 2 3'```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "sort",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_arraybufferview_sort",
  "params" : [
    ["var","JsVar","A function to use to compare array elements (or undefined)"]
  ],
  "return" : ["JsVar","This array object"],
  "return_object" : "ArrayBufferView",
  "typescript" : "sort(compareFn?: (a: number, b: number) => number): this;"
}
Do an in-place quicksort of the array

```
new Uint8Array([5,3,10,1]).sort() // returns new Uint8Array([1,3,5,10])
new Int16Array([5,-3,10]).sort((a,b)=>b-a) // returns new Int16Array([10,5,-3])
```
 */
static JsVarFloat _jswrap_arraybufferview_sort_float(JsVarFloat a, JsVarFloat b) {
  return a-b;
}
static JsVarInt _jswrap_arraybufferview_sort_int(JsVarInt a, JsVarInt b) {
  return a-b;
}

JsVar *jswrap_arraybufferview_sort(JsVar *array, JsVar *compareFn) {
  if (!jsvIsArrayBuffer(array)) return 0;
  bool isFloat = JSV_ARRAYBUFFER_IS_FLOAT(array->varData.arraybuffer.type);
  if (compareFn)
    return jswrap_array_sort(array, compareFn);
  compareFn = isFloat ?
      jsvNewNativeFunction(
          (void (*)(void))_jswrap_arraybufferview_sort_float,
          JSWAT_JSVARFLOAT|(JSWAT_JSVARFLOAT<<JSWAT_BITS)|(JSWAT_JSVARFLOAT<<(JSWAT_BITS*2))) :
      jsvNewNativeFunction(
                (void (*)(void))_jswrap_arraybufferview_sort_int,
                JSWAT_INT32|(JSWAT_INT32<<JSWAT_BITS)|(JSWAT_INT32<<(JSWAT_BITS*2)));
  JsVar *r = jswrap_array_sort(array, compareFn);
  jsvUnLock(compareFn);
  return r;
}

/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "forEach",
  "generate" : "jswrap_array_forEach",
  "params" : [
    ["function","JsVar","Function to be executed"],
    ["thisArg","JsVar","[optional] If specified, the function is called with 'this' set to thisArg"]
  ],
  "typescript" : "forEach(callbackfn: (value: number, index: number, array: T) => void, thisArg?: any): void;"
}
Executes a provided function once per array element.

```
new Uint8Array([10,20]).forEach(function(value, index) {
  print(index, value); // prints "0 10" then "1 20"
});
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "reduce",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_reduce",
  "params" : [
    ["callback","JsVar","Function used to reduce the array"],
    ["initialValue","JsVar","if specified, the initial value to pass to the function"]
  ],
  "return" : ["JsVar","The value returned by the last function called"],
  "typescript" : "reduce(callbackfn: (previousValue: number, currentValue: number, currentIndex: number, array: T) => number, initialValue?: number): number;"
}
Execute `previousValue=initialValue` and then `previousValue =
callback(previousValue, currentValue, index, array)` for each element in the
array, and finally return previousValue.

```
new Uint8Array([1,2,3]).reduce((a,b)=>a+b, 0) // returns 6
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "fill",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_fill",
  "params" : [
    ["value","JsVar","The value to fill the array with"],
    ["start","int","Optional. The index to start from (or 0). If start is negative, it is treated as length+start where length is the length of the array"],
    ["end","JsVar","Optional. The index to end at (or the array length). If end is negative, it is treated as length+end."]
  ],
  "return" : ["JsVar","This array"],
  "return_object" : "ArrayBufferView",
  "typescript" : "fill(value: number, start?: number, end?: number): T;"
}
Fill this array with the given value, for every index `>= start` and `< end`

```
new Uint8Array(4).fill(7) // returns new Uint8Array([7,7,7,7])
new Uint8Array(4).fill(7,1,3) // returns new Uint8Array([0,7,7,0])
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "filter",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_filter",
  "params" : [
    ["function","JsVar","Function to be executed"],
    ["thisArg","JsVar","[optional] If specified, the function is called with 'this' set to thisArg"]
  ],
  "return" : ["JsVar","An array containing the results"],
  "typescript" : "filter(predicate: (value: number, index: number, array: T) => any, thisArg?: any): T;"
}
Return an array which contains only those elements for which the callback
function returns 'true'

```
new Uint8Array([5,3,8,1]).filter(x=>x>3) // returns [5,8]
```

**Note:** This currently returns a normal `Array`, not an `ArrayBufferView`
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "find",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_find",
  "params" : [
    ["function","JsVar","Function to be executed"]
  ],
  "return" : ["JsVar","The array element where `function` returns `true`, or `undefined`"],
  "typescript" : "find(predicate: (value: number, index: number, obj: T) => boolean, thisArg?: any): number | undefined;"
}
Return the array element where `function` returns `true`, or `undefined` if it
doesn't returns `true` for any element.

```
new Uint8Array([5,3,8,1]).find(x=>x<4) // returns 3
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "findIndex",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_findIndex",
  "params" : [
    ["function","JsVar","Function to be executed"]
  ],
  "return" : ["JsVar","The array element's index where `function` returns `true`, or `-1`"],
  "typescript" : "findIndex(predicate: (value: number, index: number, obj: T) => boolean, thisArg?: any): number;"
}
Return the array element's index where `function` returns `true`, or `-1` if it
doesn't returns `true` for any element.

```
new Uint8Array([5,3,8,1]).findIndex(x=>x<4) // returns 1
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "reverse",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_reverse",
  "return" : ["JsVar","This array"],
  "return_object" : "ArrayBufferView",
  "typescript" : "reverse(): T"
}
Reverse the contents of this `ArrayBufferView` in-place

```
new Uint8Array([1,2,3]).reverse() // returns new Uint8Array([3,2,1])
```
 */
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "slice",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_array_slice",
  "params" : [
    ["start","int","Start index"],
    ["end","JsVar","[optional] End index"]
  ],
  "return" : ["JsVar","A new array"],
  "return_object" : "Array",
  "typescript" : "slice(start?: number, end?: number): number[];"
}
Return a copy of a portion of this array (in a new array).

 **Note:** This currently returns a normal `Array`, not an `ArrayBuffer`

```
new Uint8Array([1,2,3,4]).slice(1,3) // returns [2,3]
```
 */

 /*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "some",
  "generate" : "jswrap_array_some",
  "params" : [
    ["function","JsVar","Function to be executed"],
    ["thisArg","JsVar","[optional] If specified, the function is called with 'this' set to thisArg"]
  ],
  "return" : ["JsVar","A boolean containing the result"],
  "typescript" : "some(predicate: (value: T, index: number, array: T[]) => unknown, thisArg?: any): boolean;"
}
Return 'true' if the callback returns 'true' for any of the elements in the array

```
new Uint8Array([1,2,3]).some(x=>x>2) // returns true
```
*/
/*JSON{
  "type" : "method",
  "class" : "ArrayBufferView",
  "name" : "every",
  "generate" : "jswrap_array_every",
  "params" : [
    ["function","JsVar","Function to be executed"],
    ["thisArg","JsVar","[optional] If specified, the function is called with 'this' set to thisArg"]
  ],
  "return" : ["JsVar","A boolean containing the result"],
  "typescript" : "every(predicate: (value: T, index: number, array: T[]) => unknown, thisArg?: any): boolean;"
}
Return 'true' if the callback returns 'true' for every element in the array

```
new Uint8Array([1,2,3]).every(x=>x>2) // returns false
```
*/