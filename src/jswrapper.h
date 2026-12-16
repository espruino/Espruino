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
 * Header for auto-generated Wrapper functions
 * ----------------------------------------------------------------------------
 */

#ifndef JSWRAPPER_H_
#define JSWRAPPER_H_

#include "jsutils.h"
#include "jsvar.h"
#include "jsdevices.h"

/** This is the enum used to store how functions should be called
 * by jsnative.c.
 *
 * The first set of JSWAT_MASK bits is the return value, then following
 * is the first argument and so on:
 *
 * JSWAT_BOOL
 *   => bool()
 * JSWAT_BOOL | (JSWAT_INT<<(JSWAT_BITS)) | (JSWAT_JSVAR<<(JSWAT_BITS*2))
 *   => bool(int, JsVar*)
 *
 * JSWAT_THIS_ARG means the function also takes 'this' as its first argument:
 *
 * JSWAT_THIS_ARG | JSWAT_BOOL
 *   => bool(JsVar *parent);
 */
typedef enum {
  JSWAT_FINISH = 0, ///< no argument
  JSWAT_VOID = 0, ///< Only for return values
  JSWAT_JSVAR, ///< standard variable
  JSWAT_ARGUMENT_ARRAY, ///< a JsVar array containing all subsequent arguments
  JSWAT_BOOL, ///< boolean
  JSWAT_INT32, ///< 32 bit int
  JSWAT_PIN, ///< A pin
  JSWAT_FLOAT32, ///< 32 bit float
  JSWAT_JSVARFLOAT, ///< 64 bit float
  JSWAT__LAST = JSWAT_JSVARFLOAT,
  JSWAT_MASK = NEXT_POWER_2(JSWAT__LAST)-1,

  // should this just be executed right away and the value returned? Used to encode constants in the symbol table
  // We encode this by setting all bits in the last argument, but leaving the second-last argument as zero
  JSWAT_EXECUTE_IMMEDIATELY = 0x7000,
  // The pointer is actually the index of a symbol table (in jswSymbolTables), and jswCreateFromSymbolTable should be called with it
  // This is encoded in the same way as JSWAT_EXECUTE_IMMEDIATELY
  JSWAT_SYMBOL_TABLE = 0x6000,
  JSWAT_EXECUTE_IMMEDIATELY_MASK = 0x7E00,

  JSWAT_THIS_ARG    = 0x8000, ///< whether a 'this' argument should be tacked onto the start
  JSWAT_ARGUMENTS_MASK = 0xFFFF ^ (JSWAT_MASK | JSWAT_THIS_ARG) ///< mask for the arguments (excluding return type)
} PACKED_FLAGS JsnArgumentType;

// number of bits needed for each argument bit
#define JSWAT_BITS GET_BIT_NUMBER(JSWAT_MASK+1)

#ifndef USE_FLASH_MEMORY
#define PACKED_JSW_SYM PACKED_FLAGS
#else
// On the esp8266 we put the JswSym* structures into flash and thus must make word-sized aligned
// reads. Telling the compiler to pack the structs defeats that, so we have to take it out.
#define PACKED_JSW_SYM
#endif
#if defined(__APPLE__) && defined(__aarch64__)
/* On MacOS ARM64 specifically (not Mac x86 or other ARM64 like Rasbperry Pi), the compiler
fails to build with `ld: pointer not aligned`. See https://github.com/orgs/espruino/discussions/6632
and https://github.com/espruino/Espruino/pull/2830 */
#undef PACKED_JSW_SYM
#define PACKED_JSW_SYM __attribute__((aligned(2)))
#endif

/// This is the Structure for storing each symbol in the list of built-in symbols (in flash)
// JswSymPtr should be a multiple of 2 in length or jswBinarySearch will need READ_FLASH_UINT16
#ifndef ESPR_PACKED_SYMPTR // 'Normal' symbol storage - strOffset is *not* packed into function pointer
typedef struct {
  unsigned short strOffset;
  unsigned short functionSpec; // JsnArgumentType
  void (*functionPtr)(void);
} PACKED_JSW_SYM JswSymPtr;
// Macro used for defining entries in JswSymPtr jswSymbols_*
#define JSWSYMPTR_ENTRY(offset, argSpec, pointer) \
  { offset, argSpec, pointer}
#ifdef ESP8266 // ESP8266 doesn't like unaligned accesses (#2687)
#define JSWSYMPTR_OFFSET(symPtr) READ_FLASH_UINT16(&((symPtr)->strOffset))
#else
#define JSWSYMPTR_OFFSET(symPtr) ((symPtr)->strOffset)
#endif
#define JSWSYMPTR_FUNCTION_PTR(symPtr) ((symPtr)->functionPtr)
#else // ESPR_PACKED_SYMPTR - strOffset *is* packed into function pointer
// On most ARM embedded targets we know the top 12 bits of the address are 0, so we use them for storing 'strOffset'
typedef struct {
  unsigned short functionSpec; // JsnArgumentType
  // top 12 bits are used for strOffset - must mask with JSWSYMPTR_MASK
  // stored in top 12 bits, shift right with JSWSYMPTR_SHIFT
  size_t functionPtrAndStrOffset;
} PACKED_JSW_SYM JswSymPtr;
#define JSWSYMPTR_MASK 0xFFFFF // bottom 20 bits for function pointer
#define JSWSYMPTR_SHIFT 20 // top 12 bits used for String offset
// Macro used for defining entries in JswSymPtr jswSymbols_*
#define JSWSYMPTR_ENTRY(offset, argSpec, pointer) \
  { argSpec, (((size_t)pointer) + ((offset) << JSWSYMPTR_SHIFT)) }
#define JSWSYMPTR_OFFSET(symPtr) \
  ((symPtr)->functionPtrAndStrOffset >> JSWSYMPTR_SHIFT)
#define JSWSYMPTR_FUNCTION_PTR(symPtr) \
  (void (*)(void))((symPtr)->functionPtrAndStrOffset & JSWSYMPTR_MASK)
#endif

/// Information for each list of built-in symbols
typedef struct {
  const JswSymPtr *symbols;
  const char *symbolChars;
  unsigned char symbolCount;
} PACKED_JSW_SYM JswSymList;

/// Do a binary search of the symbol table list
JsVar *jswBinarySearch(const JswSymList *symbolsPtr, JsVar *parent, const char *name);

/** Given the index of a symbol table, create a 'native object' that represents it. This is a normal
 * JS object that can contain fields, but it also contains all the items in the symbol table */
JsVar *jswCreateFromSymbolTable(int tableIndex);

/** If 'name' is a built-in member of 'parent' (which is the root scope or a native object), return it
 * (it'll be created on demand). 'parentInstance' is used as 'this' for anything that is executed - it's
 * different from 'parent' when 'parent' is a prototype that we found in 'parentInstance's prototype chain.
 * Built-in objects (eg `String`) are added to 'parent', and a name is returned */
JsVar *jswFindBuiltIn(JsVar *parentInstance, JsVar *parent, const char *name);

/// Given the root scope or a native object, return the list of symbols for it
const JswSymList *jswGetSymbolListForObject(JsVar *parent);

/// If the given native object has a constructor (so can be called), return the symbol for it
const JswSymPtr *jswGetConstructor(JsVar *parent);
/// Create a native function for the constructor of a built-in object like `String`, or 0 if it has none
JsVar *jswNewConstructorFunction(JsVar *parent);

/// Given the name of an Object, see if we should set it up as a builtin or not
bool jswIsBuiltInObject(const char *name);

/** Given a variable, return the basic object name of it */
const char *jswGetBasicObjectName(JsVar *var);

/** Tasks to run on Idle. Returns true if either one of the tasks returned true (eg. they're doing something and want to avoid sleeping) */
bool jswIdle();

/** Tasks to run on Hardware Initialisation (called once at boot time, after jshInit, before jsvInit/etc) */
void jswHWInit();

/** Tasks to run on Initialisation */
void jswInit();

/** Tasks to run on Deinitialisation */
void jswKill();

/** When called with an Object, fields are added for each device that is used with estimated power usage in uA (type:'powerusage' in JSON)  */
void jswGetPowerUsage(JsVar *devices);

/** Tasks to run when a character is received on a certain event channel. True if handled and shouldn't go to IRQ (type:'EV_SERIAL1/etc' in JSON)  */
bool jswOnCharEvent(IOEventFlags channel, char charData);

/** When we receive EV_CUSTOM, this is called so any library (eg Waveform) can hook onto it (type:'EV_CUSTOM' in JSON) */
void jswOnCustomEvent(IOEventFlags eventFlags, uint8_t *data, int dataLen);

/** If we get this in 'require', do we have the object for this
  inside the interpreter already? If so, return a native object for it */
JsVar *jswGetBuiltInLibrary(const char *name);

/** If we have a built-in JS module with the given name, return the module's contents - or 0.
 * These can be added using teh followinf in the Makefile/BOARD.py file:
 *
 * JSMODULESOURCES+=path/to/modulename:path.js
 * JSMODULESOURCES+=modulename:path/to/module.js
 * JSMODULESOURCES+=_:code_to_run_at_startup.js
 *
 *  */
const char *jswGetBuiltInJSLibrary(const char *name);

/** Return a comma-separated list of built-in libraries */
const char *jswGetBuiltInLibraryNames();

#ifdef USE_CALLFUNCTION_HACK
// on Emscripten and i386 we cant easily hack around function calls with floats/etc, plus we have enough
// resources, so just brute-force by handling every call pattern we use in a switch
JsVar *jswCallFunctionHack(void *function, JsnArgumentType argumentSpecifier, JsVar *thisParam, JsVar **paramData, int paramCount);
#endif

#endif // JSWRAPPER_H_
