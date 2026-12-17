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
 * Recursive descent JIT - code generator functions shared by all CPUs
 * (CPU specific code is in jsjitc_arm_thumb.c, jsjitc_xtensa.c, jsjitc_riscv.c)
 * ----------------------------------------------------------------------------

 See README_JIT.md
*/
#ifdef ESPR_JIT

#include "jsjitc.h"
#include "jsinteractive.h"
#include "jsflags.h"

// JIT state
JsjInfo *jit;

const char *jsjcGetTypeName(JsjValueType t) {
  switch(t) {
    case JSJVT_UNDEFINED: return "undefined";
    case JSJVT_BOOL: return "bool";
    case JSJVT_INT: return "int";
    case JSJVT_JSVAR: return "JsVar";
    case JSJVT_JSVAR_NO_NAME: return "JsVar-value";
    default: return "int var";
  }
}

#ifndef ESPR_SAVE_ON_FLASH_JIT
void jsjcDebugPrintf(const char *fmt, ...) {
  if (jsFlags & JSF_JIT_DEBUG) {
    if (fmt[0]==';') { // just a comment - don't add address
      jsiConsolePrintf("      ");
    } else {
      if (!jit->blockCount) jsiConsolePrintf("%6x: ", jsjcGetByteCount());
      else jsiConsolePrintf("       : ");
    }
    va_list argp;
    va_start(argp, fmt);
    vcbprintf((vcbprintf_callback)jsiConsolePrint,0, fmt, argp);
    va_end(argp);
  }
}
#endif

// flush any previously stored code (for peephole optimisations)
void jsjcFlushCode() {
  if (jit->hasLastCode) {
    char *bytes = (char *)&jit->lastCode;
    //jsvAppendStringBuf(jit->code, bytes, 2);
    jsvStringIteratorAppend(&jit->codeIt, bytes[0]);
    jsvStringIteratorAppend(&jit->codeIt, bytes[1]);
    jit->lastCode = 0;
    jit->hasLastCode = false;
  }
}

void jsjcStart(JsjInfo *_jit) {
  jit = _jit;
  jit->phase = JSJP_UNKNOWN;
  jit->code = jsvNewFromEmptyString();
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jit->hasLastCode = 0;
  jit->initCode = jsvNewFromEmptyString(); // FIXME: maybe we don't need this?
  jit->blockCount = 0;
  jit->vars = jsvNewObject();
  jit->varCount = 0;
  jit->intVarCount = 0;
  jit->regionDepth = 0;
  jit->scanAssignVar = 0;
  jit->stackDepth = 0;
  jit->regsInUse = 0;
#if defined(ESP32) && (defined(__XTENSA__) || defined(__riscv))
  jit->data = jsvNewFromEmptyString(); // literals and strings go in a separate data area
#else
  jit->data = 0;
#endif
}

// Called before start of a block of code. Returns the old code jsVar that should be passed into jsjcStopBlock
JsVar *jsjcStartBlock() {
  if (jit->phase != JSJP_EMIT) return 0; // ignore block changes if not in emit phase
  jsjcFlushCode();
  JsVar *v = jit->code;
  jsvStringIteratorFree(&jit->codeIt);
  jit->code = jsvNewFromEmptyString();
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jit->blockCount++;
  return v;
}

// Called to start writing to 'init code' (which is inserted before everything else). Returns the old code jsVar that should be passed into jsjcStopBlock
JsVar *jsjcStartInitCodeBlock() {
  jsjcFlushCode();
  JsVar *v = jit->code;
  jsvStringIteratorFree(&jit->codeIt);
  jit->code = jsvLockAgain(jit->initCode);
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jsvStringIteratorGotoEnd(&jit->codeIt);
  jit->blockCount++;
  return v;
}

// Called when JIT output stops, pass it the return value from jsjcStartBlock. Returns the code parsed in the block
JsVar *jsjcStopBlock(JsVar *oldBlock) {
  if (jit->phase != JSJP_EMIT) return 0; // ignore block changes if not in emit phase
  jsjcFlushCode();
  JsVar *v = jit->code;
  jsvStringIteratorFree(&jit->codeIt);
  jit->code = oldBlock;
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jsvStringIteratorGotoEnd(&jit->codeIt);
  jit->blockCount--;
  return v;
}

// Emit a whole block of code
void jsjcEmitBlock(JsVar *block) {
  DEBUG_JIT("... code block ...\n");
  jsjcFlushCode();
  jsvStringIteratorAppendString(&jit->codeIt, block, 0, JSVAPPENDSTRINGVAR_MAXLENGTH);
}

int jsjcGetByteCount() {
  return jsvGetStringLength(jit->code) + (jit->hasLastCode?2:0);
}

void jsjcLiteral64(int reg, uint64_t data) {
  jsjcLiteral32(reg, (uint32_t)data);
  jsjcLiteral32(reg+1, (uint32_t)(data>>32));
}

// Convert the var type in the given reg to a JsVar
JsjValueType jsjcConvertToJsVar(int reg, JsjValueType varType) {
  if (varType==JSJVT_UNDEFINED)
    return JSJVT_JSVAR_NO_NAME;
  if (varType==JSJVT_JSVAR || varType==JSJVT_JSVAR_NO_NAME)
    return varType; // no conversion needed
  if (varType==JSJVT_BOOL) {
    if (reg) jsjcMov(0, reg);
    jsjcCall(jsvNewFromBool); // FIXME: what about clobbering r1-r3? Do a push/pop?
    if (reg) jsjcMov(reg, 0);
    return JSJVT_JSVAR_NO_NAME;
  }
  if (varType==JSJVT_INT) {
    if (reg) jsjcMov(0, reg);
    jsjcCall(jsvNewFromInteger); // FIXME: what about clobbering r1-r3? Do a push/pop?
    if (reg) jsjcMov(reg, 0);
    return JSJVT_JSVAR_NO_NAME;
  }
  assert(0);
  return JSJVT_UNDEFINED;
}

// Get the type of the variable on the top of the stack
JsjValueType jsjcGetTopType() {
  assert(jit->stackDepth>0);
  if (jit->stackDepth==0) return JSJVT_UNDEFINED; // Error!
  if (jit->stackDepth>JSJ_TYPE_STACK_SIZE) return JSJVT_JSVAR; // If too many types, assume JSVAR (we convert when we push)
  JsjValueType t = jit->typeStack[jit->stackDepth-1];
  return (t>=JSJVT_INT_VAR) ? JSJVT_INT : t;
}

// If the top of the stack was read from an int variable, return its index, or -1
int jsjcGetTopIntVar() {
  if (jit->stackDepth==0 || jit->stackDepth>JSJ_TYPE_STACK_SIZE) return -1;
  return (int)jit->typeStack[jit->stackDepth-1] - JSJVT_INT_VAR; // negative if not an int var
}

/// Get the number of a register that we're free to use (or error is none free) and mark as in use
int jsjcClaimFreeReg() {
  int reg = 4;
  while (jit->regsInUse & (1<<reg)) reg++;
  if (reg>7) jsExceptionHere(JSET_ERROR, "JIT: too many registers needed");
  jit->regsInUse |= 1<<reg;
  return reg;
}

/// Mark a register returned by jsjcClaimFreeReg as unused
void jsjcReturnFreeReg(int reg) {
  jit->regsInUse &= ~(1<<reg);
}

#if defined(ESP32) && (defined(__XTENSA__) || defined(__riscv))
// Append all of 'src' to the string iterator 'dst'
static void jsjcCopy(JsvStringIterator *dst, JsVar *src) {
  JsvStringIterator it;
  jsvStringIteratorNew(&it, src, 0);
  while (jsvStringIteratorHasChar(&it))
    jsvStringIteratorSetCharAndNext(dst, jsvStringIteratorGetCharAndNext(&it));
  jsvStringIteratorFree(&it);
}

// Xtensa and RISC-V: called when JIT output stops. Output (flat strings are 4 byte aligned): [code length (4 bytes)][code][pad to 4][data]
JsVar *jsjcStop() {
  DEBUG_JIT("; VARS: %j\n", jit->vars);
  jsvUnLock(jit->vars);
  jit->vars = 0;
  assert(jspHasError() || jit->stackDepth == 0); // stack depth may be wrong if there's an exception
  assert(jit->blockCount==0);
  size_t codeLen = jsvGetStringLength(jit->initCode) + jsvGetStringLength(jit->code);
  size_t codeLenPadded = (codeLen+3)&~(size_t)3;
  size_t dataLen = jit->data ? jsvGetStringLength(jit->data) : 0;
  JsVar *flat = jsvNewFlatStringOfLength((unsigned int)(4 + codeLenPadded + dataLen));
  if (flat) {
    JsvStringIterator dst;
    jsvStringIteratorNew(&dst, flat, 0);
    for (int i=0;i<4;i++)
      jsvStringIteratorSetCharAndNext(&dst, (char)((codeLen>>(i*8))&0xFF));
    jsjcCopy(&dst, jit->initCode);
    jsjcCopy(&dst, jit->code);
    for (size_t i=codeLen;i<codeLenPadded;i++)
      jsvStringIteratorSetCharAndNext(&dst, 0);
    if (jit->data) jsjcCopy(&dst, jit->data);
    jsvStringIteratorFree(&dst);
  } else if (!jspHasError()) // otherwise the function silently falls back to the interpreter
    jsExceptionHere(JSET_ERROR, "JIT: not enough contiguous memory for %d bytes of code+data", (int)(4 + codeLenPadded + dataLen));
  jsvStringIteratorFree(&jit->codeIt);
  jsvUnLock(jit->code);
  jit->code = 0;
  jsvUnLock(jit->initCode);
  jit->initCode = 0;
  jsvUnLock(jit->data);
  jit->data = 0;
  jit = NULL;
  return flat;
}
#endif

#endif /* ESPR_JIT */
