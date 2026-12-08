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
 * JIT code generator for Xtensa (ESP32, ESP32S3) - windowed ABI
 * Implements the interface in src/jsjitc.h
 *
 * The parser (jsjit.c) is written for ARM, so we map its model:
 *
 *  - Registers: r0..r3 -> a10..a13 (arguments/return value for CALLX8,
 *    clobbered by calls like on ARM), r4..r7 -> a4..a7 (preserved by calls).
 *    a2 holds the data area base address (passed in when the code is called),
 *    a8/a9 are scratch.
 *  - Stack: Xtensa has no PUSH/POP and a1 must stay 16 byte aligned, so we
 *    reserve JSJXT_STACK_WORDS words in the frame (ENTRY) and push/pop with
 *    S32I/L32I. Stack item i is at a1 + 4*(JSJXT_STACK_WORDS-1-i), so like on
 *    ARM the stack grows down and 'SP' (top item) + 4 is the item before.
 *    The stack depth is known at compile time (jit->stackDepth).
 *  - Calls: a 5th argument is passed on the stack on ARM ([SP]), so we load
 *    the top stack item into a14 before every call.
 *  - Flags: Xtensa has no condition flags, so jsjcCompareImm puts reg-literal
 *    in a9 and jsjcBranchConditionalRelative tests a9.
 *  - Literals and strings go in a separate data area (not inside the code)
 *    which is addressed via a2: code is executed from IRAM, which can't be
 *    read with byte loads, and code blocks get moved around while parsing so
 *    PC-relative L32R literals would break.
 *
 * Output of jsjcStop (flat string): [code length (4 bytes)][code][pad to 4][data]
 * jsjcXtensaCallFunction copies code to IRAM and data to RAM and calls it.
 * ----------------------------------------------------------------------------
 */
#ifdef ESPR_JIT_XTENSA

#if !defined(__XTENSA__) || !defined(__XTENSA_WINDOWED_ABI__)
#error "jsjitc_xtensa.c needs Xtensa with windowed ABI"
#endif

#include "jsjitc.h"
#include "jsjitc_xtensa.h"
#include "jsinteractive.h"
#include "jsflags.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32S3 && CONFIG_ESP_SYSTEM_MEMPROT_FEATURE
#if CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK
#error "JIT on ESP32-S3 with memory protection needs CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK=n"
#endif
/* Memory protection makes internal SRAM above the I/D split line (the heap, so also the
JsVars) writable on the data bus but not executable on the instruction bus. It isn't
locked, so we allow execution there only while JIT code runs */
#include "esp_memprot.h"
#include "esp_private/esp_memprot_internal.h"
#define JSJXT_EXEC_WINDOW
#endif

#define JSJ_MIN_FREE_STACK 2048 // C stack we need left before running JIT code
#define JSJXT_STACK_WORDS 64 // max items on the JIT stack
#define JSJXT_FRAME_SIZE (JSJXT_STACK_WORDS*4 + 32) // + 32 bytes register save area at the top of the frame
#define JSJXT_DATA_REG XT_A2 // holds the address of the data area
#define JSJXT_CMP_REG XT_A9 // holds result of jsjcCompareImm

// JIT state
JsjInfo *jit;
// Data area (literals and strings)
static JsVar *jitData;

static const char *jsjcGetTypeName(JsjValueType t) {
  switch(t) {
    case JSJVT_UNDEFINED: return "undefined";
    case JSJVT_BOOL: return "bool";
    case JSJVT_INT: return "int";
    case JSJVT_JSVAR: return "JsVar";
    case JSJVT_JSVAR_NO_NAME: return "JsVar-value";
    default: return "unknown";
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

// ARM register number (r0..r7) -> Xtensa address register
static int jsjcXtReg(int reg) {
  assert(reg>=0 && reg<8);
  return (reg<4) ? (XT_A10+reg) : reg;
}

// Offset from a1 of the given stack item (0 = first pushed)
static int jsjcXtStackOffset(int item) {
  return 4*(JSJXT_STACK_WORDS-1-item);
}

static void jsjcEmit24(uint32_t insn) {
  jsvStringIteratorAppend(&jit->codeIt, (char)(insn&0xFF));
  jsvStringIteratorAppend(&jit->codeIt, (char)((insn>>8)&0xFF));
  jsvStringIteratorAppend(&jit->codeIt, (char)((insn>>16)&0xFF));
}

// at = as + offset
static void jsjcXtAddImm(int at, int as, int offset) {
  if (offset>=-128 && offset<128) {
    jsjcEmit24(xtADDI(at, as, offset));
  } else if (offset>=-2048 && offset<2048 && at!=as) {
    jsjcEmit24(xtMOVI(at, offset));
    jsjcEmit24(xtADD(at, as, at));
  } else if (offset>=-32768 && offset<32512) {
    int hi = (offset+128)>>8;
    jsjcEmit24(xtADDMI(at, as, hi<<8));
    if (offset-(hi<<8)) jsjcEmit24(xtADDI(at, at, offset-(hi<<8)));
  } else
    jsExceptionHere(JSET_ERROR, "JIT: offset %d out of range", offset);
}

// Add bytes to the data area and return their offset
static int jsjcXtAddData(const char *data, int len, int align) {
  int offset = (int)jsvGetStringLength(jitData);
  while (offset & (align-1)) {
    jsvAppendCharacter(jitData, 0);
    offset++;
  }
  jsvAppendStringBuf(jitData, data, (size_t)len);
  return offset;
}

// Load a 32 bit literal into an Xtensa register
static void jsjcXtLiteral32(int at, uint32_t data) {
  int32_t v = (int32_t)data;
  if (v>=-2048 && v<2048) {
    jsjcEmit24(xtMOVI(at, v));
  } else { // put it in the data area
    int offset = jsjcXtAddData((char*)&data, 4, 4);
    if (offset<1024) {
      jsjcEmit24(xtL32I(at, JSJXT_DATA_REG, offset));
    } else {
      jsjcXtAddImm(at, JSJXT_DATA_REG, offset);
      jsjcEmit24(xtL32I(at, at, 0));
    }
  }
}

void jsjcStart(JsjInfo *_jit) {
  jit = _jit;
  jit->phase = JSJP_UNKNOWN;
  jit->code = jsvNewFromEmptyString();
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jit->hasLastCode = 0;
  jit->initCode = jsvNewFromEmptyString();
  jit->blockCount = 0;
  jit->vars = jsvNewObject();
  jit->varCount = 0;
  jit->stackDepth = 0;
  jit->regsInUse = 0;
  jitData = jsvNewFromEmptyString();
}

// Append all of 'src' to the string iterator 'dst'
static void jsjcXtCopy(JsvStringIterator *dst, JsVar *src) {
  JsvStringIterator it;
  jsvStringIteratorNew(&it, src, 0);
  while (jsvStringIteratorHasChar(&it))
    jsvStringIteratorSetCharAndNext(dst, jsvStringIteratorGetCharAndNext(&it));
  jsvStringIteratorFree(&it);
}

JsVar *jsjcStop() {
  DEBUG_JIT("; VARS: %j\n", jit->vars);
  jsvUnLock(jit->vars);
  jit->vars = 0;
  assert(jspHasError() || jit->stackDepth == 0); // stack depth may be wrong if there's an exception
  assert(jit->blockCount==0);
  // Output: [code length (4 bytes)][initCode+code][pad to 4][data]
  size_t codeLen = jsvGetStringLength(jit->initCode) + jsvGetStringLength(jit->code);
  size_t codeLenPadded = (codeLen+3)&~(size_t)3;
  size_t dataLen = jitData ? jsvGetStringLength(jitData) : 0;
  JsVar *flat = jsvNewFlatStringOfLength((unsigned int)(4 + codeLenPadded + dataLen));
  if (flat) {
    JsvStringIterator dst;
    jsvStringIteratorNew(&dst, flat, 0);
    for (int i=0;i<4;i++)
      jsvStringIteratorSetCharAndNext(&dst, (char)((codeLen>>(i*8))&0xFF));
    jsjcXtCopy(&dst, jit->initCode);
    jsjcXtCopy(&dst, jit->code);
    for (size_t i=codeLen;i<codeLenPadded;i++)
      jsvStringIteratorSetCharAndNext(&dst, 0);
    if (jitData) jsjcXtCopy(&dst, jitData);
    jsvStringIteratorFree(&dst);
  } else if (!jspHasError()) // otherwise the function silently falls back to the interpreter
    jsExceptionHere(JSET_ERROR, "JIT: not enough contiguous memory for %d bytes of code+data", (int)(4 + codeLenPadded + dataLen));
  jsvStringIteratorFree(&jit->codeIt);
  jsvUnLock(jit->code);
  jit->code = 0;
  jsvUnLock(jit->initCode);
  jit->initCode = 0;
  jsvUnLock(jitData);
  jitData = 0;
  jit = NULL;
  return flat;
}

// Called before start of a block of code. Returns the old code jsVar that should be passed into jsjcStopBlock
JsVar *jsjcStartBlock() {
  if (jit->phase != JSJP_EMIT) return 0; // ignore block changes if not in emit phase
  JsVar *v = jit->code;
  jsvStringIteratorFree(&jit->codeIt);
  jit->code = jsvNewFromEmptyString();
  jsvStringIteratorNew(&jit->codeIt, jit->code, 0);
  jit->blockCount++;
  return v;
}

// Called to start writing to 'init code' (which is inserted before everything else). Returns the old code jsVar that should be passed into jsjcStopBlock
JsVar *jsjcStartInitCodeBlock() {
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
  jsvStringIteratorAppendString(&jit->codeIt, block, 0, JSVAPPENDSTRINGVAR_MAXLENGTH);
}

int jsjcGetByteCount() {
  return (int)jsvGetStringLength(jit->code);
}

void jsjcLiteral8(int reg, uint8_t data) {
  DEBUG_JIT("MOVI a%d,#%d\n", jsjcXtReg(reg), data);
  jsjcEmit24(xtMOVI(jsjcXtReg(reg), data));
}

void jsjcLiteral16(int reg, bool hi16, uint16_t data) {
  if (hi16) { // not used by jsjit.c
    jsExceptionHere(JSET_ERROR, "JIT: jsjcLiteral16 hi16 not implemented");
    return;
  }
  jsjcLiteral32(reg, data);
}

void jsjcLiteral32(int reg, uint32_t data) {
  DEBUG_JIT("MOV a%d,#0x%08x\n", jsjcXtReg(reg), data);
  jsjcXtLiteral32(jsjcXtReg(reg), data);
}

void jsjcLiteral64(int reg, uint64_t data) {
  jsjcLiteral32(reg, (uint32_t)data);
  jsjcLiteral32(reg+1, (uint32_t)(data>>32));
}

#ifdef DEBUG_JIT_CALLS
void _jsjcCall(void *c, const char *name) {
#else
void jsjcCall(void *c) {
#endif
  DEBUG_JIT("MOV a8,#0x%08x\n", (uint32_t)(size_t)c);
  jsjcXtLiteral32(XT_A8, (uint32_t)(size_t)c);
  if (jit->stackDepth>0) { // ARM passes a 5th argument at [SP] - we pass it in a14
    DEBUG_JIT("L32I a14,a1,#%d   (5th arg)\n", jsjcXtStackOffset(jit->stackDepth-1));
    jsjcEmit24(xtL32I(XT_A14, XT_A1, jsjcXtStackOffset(jit->stackDepth-1)));
  }
#ifdef DEBUG_JIT_CALLS
  DEBUG_JIT("CALLX8 a8 (%s)\n", name);
#else
  DEBUG_JIT("CALLX8 a8\n");
#endif
  jsjcEmit24(xtCALLX8(XT_A8));
}

// Store a string of data and put the address in a register. Returns the length
int jsjcLiteralString(int reg, JsVar *str, bool nullTerminate) {
  int len = (int)jsvGetStringLength(str);
  int offset = (int)jsvGetStringLength(jitData);
  jsvAppendStringVarComplete(jitData, str);
  if (nullTerminate) jsvAppendCharacter(jitData, 0);
  DEBUG_JIT("ADD a%d,a2,#%d (string %q)\n", jsjcXtReg(reg), offset, str);
  jsjcXtAddImm(jsjcXtReg(reg), JSJXT_DATA_REG, offset);
  return len;
}

// Compare a register with a literal. jsjcBranchConditionalRelative can then be called
void jsjcCompareImm(int reg, int literal) {
  // No flags on Xtensa, so we store reg-literal in a9 and test that when branching
  DEBUG_JIT("SUB a9,a%d,#%d\n", jsjcXtReg(reg), literal);
  if (literal==0)
    jsjcEmit24(xtMOV(JSJXT_CMP_REG, jsjcXtReg(reg)));
  else
    jsjcXtAddImm(JSJXT_CMP_REG, jsjcXtReg(reg), -literal);
}

// Get length of jsjcBranchRelative in bytes
int jsjcGetBranchRelativeLength(int bytes) {
  return 3; // J
}

// Jump a number of bytes forward or back (from the end of this instruction), return number of bytes used for op
int jsjcBranchRelative(int bytes, JsjsEmitOptions options) {
  /* jsjit.c expects JSJC_FORCE_4BYTE branches to be exactly 4 bytes long, so then
  we add a padding byte after the J. It is never executed, as J doesn't fall through */
  int len = (options&JSJC_FORCE_4BYTE) ? 4 : 3;
  // J: target = pc + 4 + offset
  int offset = bytes + len - 4;
  DEBUG_JIT("J %s%d (addr 0x%04x)\n", (bytes>=0)?"+":"", bytes, jsjcGetByteCount()+len+bytes);
  if (offset<-131072 || offset>=131072) {
    jsExceptionHere(JSET_ERROR, "JIT: J jump (%d) out of range", bytes);
    return 0;
  }
  jsjcEmit24(xtJ(offset));
  if (len==4) jsvStringIteratorAppend(&jit->codeIt, 0); // padding
  return len;
}

// Get length of jsjcBranchConditionalRelative in bytes
int jsjcGetBranchConditionalRelativeLength(int bytes) {
  // short: B<c>Z a9 (3 bytes), long: B<!c>Z a9 over a J (6 bytes)
  if (bytes-1<-2048 || bytes-1>=2048) return 6;
  return 3;
}

static uint32_t jsjcXtBranchZ(JsjAsmCondition cond, int offset) {
  switch (cond) {
    case JSJAC_EQ: return xtBEQZ(JSJXT_CMP_REG, offset);
    case JSJAC_NE: return xtBNEZ(JSJXT_CMP_REG, offset);
    case JSJAC_MI:
    case JSJAC_LT: return xtBLTZ(JSJXT_CMP_REG, offset);
    case JSJAC_PL:
    case JSJAC_GE: return xtBGEZ(JSJXT_CMP_REG, offset);
    default:
      jsExceptionHere(JSET_ERROR, "JIT: branch condition %d not implemented", cond);
      return xtNOP();
  }
}

static JsjAsmCondition jsjcXtInvertCondition(JsjAsmCondition cond) {
  switch (cond) {
    case JSJAC_EQ: return JSJAC_NE;
    case JSJAC_NE: return JSJAC_EQ;
    case JSJAC_MI:
    case JSJAC_LT: return JSJAC_GE;
    case JSJAC_PL:
    case JSJAC_GE: return JSJAC_LT;
    default: return cond; // error raised by jsjcXtBranchZ
  }
}

// Jump a number of bytes forward or back (from the end of this instruction), based on jsjcCompareImm, return number of bytes used for op
int jsjcBranchConditionalRelative(JsjAsmCondition cond, int bytes, JsjsEmitOptions options) {
  if (jsjcGetBranchConditionalRelativeLength(bytes)==3 && !(options&JSJC_FORCE_4BYTE)) {
    DEBUG_JIT("B%sZ a9,%s%d (addr 0x%04x)\n", &JSJAC_STRING[cond*3], (bytes>=0)?"+":"", bytes, jsjcGetByteCount()+3+bytes);
    jsjcEmit24(jsjcXtBranchZ(cond, bytes-1)); // target = pc + 4 + offset
    return 3;
  } else {
    /* jsjit.c expects JSJC_FORCE_4BYTE branches to be 4 bytes long. Forward branches
    are only used to jump over code (so 'bytes' is from the real end of the op) but
    backward ones are calculated from the start of the op + 4, so we adjust for our 6 bytes */
    if ((options&JSJC_FORCE_4BYTE) && bytes<0) bytes -= 2;
    // 6 bytes: if the inverted condition is true skip the J (target = pc + 6 = pc + 4 + 2)
    DEBUG_JIT("B%sZ a9,+3; J %s%d (addr 0x%04x)\n", &JSJAC_STRING[jsjcXtInvertCondition(cond)*3], (bytes>=0)?"+":"", bytes, jsjcGetByteCount()+6+bytes);
    if (bytes-1<-131072 || bytes-1>=131072) {
      jsExceptionHere(JSET_ERROR, "JIT: B<> jump (%d) out of range", bytes);
      return 0;
    }
    jsjcEmit24(jsjcXtBranchZ(jsjcXtInvertCondition(cond), 2));
    jsjcEmit24(xtJ(bytes-1)); // the end of the J is the end of the whole op
    return 6;
  }
}

void jsjcMov(int regTo, int regFrom) {
  if (regFrom == JSJAR_SP) { // address of the top stack item
    int offset = 4*(JSJXT_STACK_WORDS-jit->stackDepth);
    DEBUG_JIT("ADD a%d,a1,#%d   (SP)\n", jsjcXtReg(regTo), offset);
    jsjcXtAddImm(jsjcXtReg(regTo), XT_A1, offset);
    return;
  }
  DEBUG_JIT("MOV a%d,a%d\n", jsjcXtReg(regTo), jsjcXtReg(regFrom));
  jsjcEmit24(xtMOV(jsjcXtReg(regTo), jsjcXtReg(regFrom)));
}

void jsjcAdd(int regTo, int regFrom, int lit) {
  DEBUG_JIT("ADDI a%d,a%d,#%d\n", jsjcXtReg(regTo), jsjcXtReg(regFrom), lit);
  jsjcXtAddImm(jsjcXtReg(regTo), jsjcXtReg(regFrom), lit);
}

// Move negated register
void jsjcMVN(int regTo, int regFrom) {
  DEBUG_JIT("XOR a%d,a%d,-1\n", jsjcXtReg(regTo), jsjcXtReg(regFrom));
  jsjcEmit24(xtMOVI(XT_A8, -1));
  jsjcEmit24(xtXOR(jsjcXtReg(regTo), jsjcXtReg(regFrom), XT_A8));
}

// regTo = regTo & regFrom
void jsjcAND(int regTo, int regFrom) {
  DEBUG_JIT("AND a%d,a%d,a%d\n", jsjcXtReg(regTo), jsjcXtReg(regTo), jsjcXtReg(regFrom));
  jsjcEmit24(xtAND(jsjcXtReg(regTo), jsjcXtReg(regTo), jsjcXtReg(regFrom)));
}

// Convert the var type in the given reg to a JsVar
JsjValueType jsjcConvertToJsVar(int reg, JsjValueType varType) {
  if (varType==JSJVT_UNDEFINED)
    return JSJVT_JSVAR_NO_NAME;
  if (varType==JSJVT_JSVAR || varType==JSJVT_JSVAR_NO_NAME)
    return varType; // no conversion needed
  if (varType==JSJVT_BOOL) {
    if (reg) jsjcMov(0, reg);
    jsjcCall(jsvNewFromBool);
    if (reg) jsjcMov(reg, 0);
    return JSJVT_JSVAR_NO_NAME;
  }
  if (varType==JSJVT_INT) {
    if (reg) jsjcMov(0, reg);
    jsjcCall(jsvNewFromInteger);
    if (reg) jsjcMov(reg, 0);
    return JSJVT_JSVAR_NO_NAME;
  }
  assert(0);
  return JSJVT_UNDEFINED;
}

void jsjcPush(int reg, JsjValueType type) {
  DEBUG_JIT("S32I a%d,a1,#%d   (%s => stack depth %d)\n", jsjcXtReg(reg), jsjcXtStackOffset(jit->stackDepth), jsjcGetTypeName(type), jit->stackDepth+1);
  if (jit->stackDepth>=JSJXT_STACK_WORDS) {
    jsExceptionHere(JSET_ERROR, "JIT: too many items on stack");
    return;
  }
  if (jit->stackDepth>=JSJ_TYPE_STACK_SIZE) { // not enough space on type stack
    jsjcConvertToJsVar(reg, type);
    type = JSJVT_JSVAR;
  } else
    jit->typeStack[jit->stackDepth] = type;
  jsjcEmit24(xtS32I(jsjcXtReg(reg), XT_A1, jsjcXtStackOffset(jit->stackDepth)));
  jit->stackDepth++;
}

// Get the type of the variable on the top of the stack
JsjValueType jsjcGetTopType() {
  assert(jit->stackDepth>0);
  if (jit->stackDepth==0) return JSJVT_UNDEFINED; // Error!
  if (jit->stackDepth>JSJ_TYPE_STACK_SIZE) return JSJVT_JSVAR;
  return jit->typeStack[jit->stackDepth-1];
}

JsjValueType jsjcPop(int reg) {
  JsjValueType varType = jsjcGetTopType();
  if (jit->stackDepth==0) {
    jsExceptionHere(JSET_ERROR, "JIT: stack underflow");
    return varType;
  }
  jit->stackDepth--;
  DEBUG_JIT("L32I a%d,a1,#%d   (%s <= stack depth %d)\n", jsjcXtReg(reg), jsjcXtStackOffset(jit->stackDepth), jsjcGetTypeName(varType), jit->stackDepth);
  jsjcEmit24(xtL32I(jsjcXtReg(reg), XT_A1, jsjcXtStackOffset(jit->stackDepth)));
  return varType;
}

// The stack lives in the frame, so changing 'SP' needs no code
void jsjcAddSP(int amt) {
  assert((amt&3)==0 && amt>0);
  jit->stackDepth -= (amt>>2);
  DEBUG_JIT("; ADD SP,SP,#%d   (stack depth now %d)\n", amt, jit->stackDepth);
}

void jsjcSubSP(int amt) {
  assert((amt&3)==0 && amt>0);
  jit->stackDepth += (amt>>2);
  DEBUG_JIT("; SUB SP,SP,#%d   (stack depth now %d)\n", amt, jit->stackDepth);
}

// reg = mem[regAddr + offset]
void jsjcLoadImm(int reg, int regAddr, int offset) {
  assert((offset&3)==0 && offset>=0);
  if (regAddr == JSJAR_SP) {
    offset += 4*(JSJXT_STACK_WORDS-jit->stackDepth);
    regAddr = XT_A1;
  } else
    regAddr = jsjcXtReg(regAddr);
  DEBUG_JIT("L32I a%d,a%d,#%d\n", jsjcXtReg(reg), regAddr, offset);
  jsjcEmit24(xtL32I(jsjcXtReg(reg), regAddr, offset));
}

// mem[regAddr + offset] = reg
void jsjcStoreImm(int reg, int regAddr, int offset) {
  assert((offset&3)==0 && offset>=0);
  if (regAddr == JSJAR_SP) {
    offset += 4*(JSJXT_STACK_WORDS-jit->stackDepth);
    regAddr = XT_A1;
  } else
    regAddr = jsjcXtReg(regAddr);
  DEBUG_JIT("S32I a%d,a%d,#%d\n", jsjcXtReg(reg), regAddr, offset);
  jsjcEmit24(xtS32I(jsjcXtReg(reg), regAddr, offset));
}

// Function start. The windowed ABI saves registers for us
void jsjcPushAll() {
  DEBUG_JIT("ENTRY a1,#%d\n", JSJXT_FRAME_SIZE);
  jsjcEmit24(xtENTRY(XT_A1, JSJXT_FRAME_SIZE));
}

// Function end. Return value is in r0 (a10), but the windowed ABI returns in a2
void jsjcPopAllAndReturn() {
  DEBUG_JIT("MOV a2,a10\n");
  jsjcEmit24(xtMOV(XT_A2, XT_A10));
  DEBUG_JIT("RETW\n");
  jsjcEmit24(xtRETW());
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

/// Call JIT code (on S3 with memory protection, allow execution from the heap while it runs)
static JsVar *jsjcXtensaRun(JsVar *(*fn)(unsigned char *), unsigned char *data) {
#ifdef JSJXT_EXEC_WINDOW
  uint32_t oldFlags = MEMPROT_OP_NONE; // nested calls restore what the outer call set
  esp_mprot_get_pms_area(MEMPROT_PMS_AREA_IRAM0_3, &oldFlags, DEFAULT_CPU_NUM);
  esp_mprot_set_pms_area(MEMPROT_PMS_AREA_IRAM0_3, MEMPROT_OP_READ | MEMPROT_OP_EXEC, DEFAULT_CPU_NUM);
  JsVar *result = fn(data);
  esp_mprot_set_pms_area(MEMPROT_PMS_AREA_IRAM0_3, oldFlags, DEFAULT_CPU_NUM);
  return result;
#else
  return fn(data);
#endif
}

/// Execute code created by jsjcStop: run it in place if possible, otherwise copy code to IRAM (32 bit writes only) and data to RAM, then call it
JsVar *jsjcXtensaCallFunction(JsVar *functionCode) {
  /* Each nested JIT call needs about 0.5KB of C stack, and jspeFunctionCall only checks for
  512 bytes left - not enough to create the 'Too much recursion' exception afterwards
  (crash with deep JIT recursion). So stop earlier, while there is room for the exception */
  if (jsuGetFreeStack() < JSJ_MIN_FREE_STACK) {
    jsExceptionHere(JSET_ERROR, "Too much recursion - the stack is about to overflow");
    return 0; // no jspSetInterrupted: the exception unwinds the JIT calls and try/catch still works
  }
  unsigned char *p = (unsigned char *)jsvGetFlatStringPointer(functionCode);
  if (!p) return 0;
  size_t len = jsvGetStringLength(functionCode);
  size_t codeLen = (size_t)p[0] | ((size_t)p[1]<<8) | ((size_t)p[2]<<16) | ((size_t)p[3]<<24);
  size_t codeLenPadded = (codeLen+3)&~(size_t)3;
  if (4+codeLenPadded > len) return 0;
  size_t dataLen = len - 4 - codeLenPadded;
#if CONFIG_IDF_TARGET_ESP32S3
  /* ESP32-S3: internal SRAM is mapped on the data and the instruction bus at a fixed
  offset, so we can run the code where it is (not if the JsVars are in PSRAM, and the
  data area needs 4 byte alignment for L32I) */
  if (!((size_t)p & 3) && esp_ptr_in_diram_dram(p) && esp_ptr_in_diram_dram(p+len-1)) {
    __asm__ __volatile__("memw\n isync" ::: "memory");
    JsVar *(*fnInPlace)(unsigned char *) = (JsVar *(*)(unsigned char *))esp_ptr_diram_dram_to_iram(p+4);
    return jsjcXtensaRun(fnInPlace, p+4+codeLenPadded);
  }
#endif
#ifdef JSJXT_EXEC_WINDOW
  // no executable heap: use internal RAM on the data bus and run it via the instruction bus
  uint32_t *code = heap_caps_malloc(codeLenPadded, MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT);
  if (code && !esp_ptr_in_diram_dram(code)) {
    heap_caps_free(code);
    code = 0;
  }
#else
  uint32_t *code = heap_caps_malloc(codeLenPadded, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
#endif
  unsigned char *data = dataLen ? heap_caps_malloc(dataLen, MALLOC_CAP_8BIT) : 0;
  if (!code || (dataLen && !data)) {
    heap_caps_free(code);
    heap_caps_free(data);
    jsExceptionHere(JSET_ERROR, "JIT: not enough memory to execute");
    return 0;
  }
  const unsigned char *src = p+4;
  for (size_t i=0;i<codeLenPadded/4;i++,src+=4)
    code[i] = (uint32_t)src[0] | ((uint32_t)src[1]<<8) | ((uint32_t)src[2]<<16) | ((uint32_t)src[3]<<24);
  if (dataLen) memcpy(data, p+4+codeLenPadded, dataLen);
  __asm__ __volatile__("memw\n isync" ::: "memory"); // make sure the code is written before we execute it
#ifdef JSJXT_EXEC_WINDOW
  JsVar *(*fn)(unsigned char *) = (JsVar *(*)(unsigned char *))esp_ptr_diram_dram_to_iram(code);
#else
  JsVar *(*fn)(unsigned char *) = (JsVar *(*)(unsigned char *))code;
#endif
  JsVar *result = jsjcXtensaRun(fn, data);
  heap_caps_free(code);
  heap_caps_free(data);
  return result;
}

#endif /* ESPR_JIT_XTENSA */
