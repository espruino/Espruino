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
 * Recursive descent JIT - code generator for ARM Thumb-2
 * ----------------------------------------------------------------------------

 https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions?lang=en
 https://web.eecs.umich.edu/~prabal/teaching/eecs373-f11/readings/ARMv7-M_ARM.pdf

 See README_JIT.md
*/
#ifdef ESPR_JIT
#if defined(__thumb__) || defined(__thumb2__)

#if defined(LINUX) && defined(DEBUG)
#define JIT_OUTPUT_FILE "jit.bin"
#endif

#include "jsjitc.h"
#include "jsinteractive.h"
#include "jsflags.h"
#include "jsnative.h"

#ifdef JIT_OUTPUT_FILE
#include <stdio.h>
#endif

const char *JSJAC_STRINGS = JSJAC_STRING;

JsVar *jsjcStop() {
  DEBUG_JIT("; VARS: %j\n", jit->vars);
  jsvUnLock(jit->vars);
  jit->vars = 0;
  assert(jspHasError() || jit->stackDepth == 0); // stack depth may be wrong if there's an exception

  assert(jit->blockCount==0);
#ifdef JIT_OUTPUT_FILE
  FILE *f = fopen(JIT_OUTPUT_FILE, "wb");
  JSV_GET_AS_CHAR_ARRAY(icPtr, icLen, jit->initCode);
  if (icPtr) fwrite(icPtr, 1, icLen, f);
  JSV_GET_AS_CHAR_ARRAY(cPtr, cLen, jit->code);
  if (cPtr) fwrite(cPtr, 1, cLen, f);
  fclose(f);
#endif
  // Like AsFlatString but we need to concat two blocks instead
  jsjcFlushCode();
  size_t len = jsvGetStringLength(jit->code) + jsvGetStringLength(jit->initCode);
  JsVar *flat = jsvNewFlatStringOfLength((unsigned int)len);
  if (flat) {
    JsvStringIterator src;
    JsvStringIterator dst;
    jsvStringIteratorNew(&src, jit->initCode, 0);
    jsvStringIteratorNew(&dst, flat, 0);
    while (jsvStringIteratorHasChar(&src)) {
      jsvStringIteratorSetCharAndNext(&dst, jsvStringIteratorGetCharAndNext(&src));
    }
    jsvStringIteratorFree(&src);
    jsvStringIteratorNew(&src, jit->code, 0);
    while (jsvStringIteratorHasChar(&src)) {
      jsvStringIteratorSetCharAndNext(&dst, jsvStringIteratorGetCharAndNext(&src));
    }
    jsvStringIteratorFree(&src);
    jsvStringIteratorFree(&dst);
  }
  jsvStringIteratorFree(&jit->codeIt);
  jsvUnLock(jit->code);
  jit->code = 0;
  jsvUnLock(jit->initCode);
  jit->code = 0;
  jit = NULL;
  return flat;
}

void jsjcEmit16(uint16_t v) {
  if (jit->hasLastCode) {
    if (jit->lastCode==0b1011010000000001 && v==0b1011110000000001) {
      jit->hasLastCode = false;
      DEBUG_JIT("PEEPHOLE: PUSH r0 + POP r0 => nop\n");
      return;
    }
    if (jit->lastCode==0b1011010000000001 && v==0b1011110000010000) {
      jit->lastCode = 17924;
      DEBUG_JIT("PEEPHOLE: PUSH r0 + POP r4 => MOV r4,r0\n");
      return;
    }
  }
  jsjcFlushCode();
  jit->hasLastCode = true;
  jit->lastCode = v;
}

void jsjcLiteral8(int reg, uint8_t data) {
  assert(reg<8);
  // https://web.eecs.umich.edu/~prabal/teaching/eecs373-f11/readings/ARMv7-M_ARM.pdf page 347
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/MOV--immediate-
  int n = 0b0010000000000000 | (reg<<8) | data;
  jsjcEmit16((uint16_t)n);
}

void jsjcLiteral16(int reg, bool hi16, uint16_t data) {
  assert(reg<16);
  // https://web.eecs.umich.edu/~prabal/teaching/eecs373-f11/readings/ARMv7-M_ARM.pdf page 347
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/MOV--immediate-
  int imm4,i,imm3,imm8;
  imm4 = (data>>12)&15;
  i = (data>>11)&1;
  imm3 = (data>>8)&7;
  imm8 = data&255;
  jsjcEmit16((uint16_t)(0b1111001001000000 | (hi16?(1<<7):0)|  (i<<10) | imm4));
  jsjcEmit16((uint16_t)((imm3<<12) | imm8 | (reg<<8)));
}

void jsjcLiteral32(int reg, uint32_t data) {
  DEBUG_JIT("MOV r%d,#0x%08x\n", reg,data);
  // bit shifted 8 bits? https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Immediate-constants/Encoding?lang=en
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/MOVT
  if (data<256) {
    jsjcLiteral8(reg, (uint8_t)data);
  } else if (data<65536) {
    jsjcLiteral16(reg, false, (uint16_t)data);
  } else {
    // FIXME - what about signed values?
    jsjcLiteral16(reg, false, (uint16_t)data);
    jsjcLiteral16(reg, true, (uint16_t)(data>>16));
  }
}

int jsjcLiteralString(int reg, JsVar *str, bool nullTerminate) {
  /* We store the String data here in-line, so store the PC location then jump forward over the data. */
  int len = (int)jsvGetStringLength(str);
  int realLen = len + (nullTerminate?1:0);
  if (realLen&1) realLen++; // pad to even bytes
  int branchLen = jsjcGetBranchRelativeLength(realLen);
  // Write location of data to register
  jsjcMov(reg, JSJAR_PC);
  if (branchLen>2) jsjcAdd(reg,reg,branchLen); // double-len branch instruction, so data is off by 2 + add instr length
  // jump over the data
  jsjcBranchRelative(realLen, JSJC_NONE);
  // write the data
  DEBUG_JIT("... %d bytes data (%q) ...\n", (uint32_t)(realLen), str);
  JsvStringIterator it;
  jsvStringIteratorNew(&it, str, 0);
  for (int i=0;i<realLen;i+=2) {
    unsigned int v = (unsigned)jsvStringIteratorGetCharAndNext(&it);
    v = v | (((unsigned)jsvStringIteratorGetCharAndNext(&it)) << 8);
    jsjcEmit16((uint16_t)v);
  }
  jsvStringIteratorFree(&it);
  // we should be fine now!
  return len;
}

// Compare a register with a literal. jsjcBranchConditionalRelative can then be called
void jsjcCompareImm(int reg, int literal) {
  DEBUG_JIT("CMP r%d,#%d\n", reg, literal);
  assert(reg<16);
  assert(literal>=0 && literal<256); // only multiples of 2 bytes
  int imm8 = literal & 255;
  jsjcEmit16((uint16_t)(0b0010100000000000 | (reg<<8) | imm8)); // unconditional branch
}

// Get length of jsjcBranchRelative in bytes
int jsjcGetBranchRelativeLength(int bytes) {
  if (bytes<-2044 || bytes>=2050) // we subtract 2 later
    return 4;
  return 2;
}

// Jump a number of bytes forward or back, return number of bytes used for op
int jsjcBranchRelative(int bytes, JsjsEmitOptions options) {
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/B
  assert(!(bytes&1)); // only multiples of 2 bytes
  if (jsjcGetBranchRelativeLength(bytes)==2 && !(options&JSJC_FORCE_4BYTE)) {
    bytes -= 2; // because PC is ahead by 2
    DEBUG_JIT("B %s%d (addr 0x%04x)\n", (bytes>=0)?"+":"", (uint32_t)(bytes), jsjcGetByteCount()+bytes);
    assert(bytes>=-2048 && bytes<2048); // check it's in range...
    int imm11 = ((unsigned int)(bytes)>>1) & 2047;
    jsjcEmit16((uint16_t)(0b1110000000000000 | imm11)); // unconditional branch
    return 2;
  } else {
    // out of range, need double-size instruction
    // must pad out by 1 word because this is a double-length instruction - we just don't subtract 2 like we do for 2 byte instr
    DEBUG_JIT("B.W %s%d (addr 0x%04x)\n", (bytes>=0)?"+":"", (uint32_t)(bytes), jsjcGetByteCount()+bytes);
    int imm24 = (bytes>>1);
    int S = (imm24>>23) & 1;
    int J2 = (imm24>>22) & 1;
    int J1 = (imm24>>21) & 1;
    int I1 = !(J1^S);
    int I2 = !(J2^S);
    int imm10 = (imm24>>11) & 1023;
    int imm11 = imm24 & 2047;
    jsjcEmit16((uint16_t)(0b1111000000000000 | (S<<10) | imm10)); // conditional branch
    jsjcEmit16((uint16_t)(0b1001000000000000 | (I1<<13) | (I2<<11) | imm11)); // conditional branch
    return 4;
  }
}

// Get length of jsjcBranchConditionalRelative in bytes
int jsjcGetBranchConditionalRelativeLength(int bytes) {
  if (bytes<-254 || bytes>=258) // we subtract 2 later
    return 4;
  return 2;
}

// Jump a number of bytes forward or back, based on condition flags, return number of bytes used for op
int jsjcBranchConditionalRelative(JsjAsmCondition cond, int bytes, JsjsEmitOptions options) {
  assert(cond<14); // JSJAC_AL has a special meaning for these instructions
  assert(cond!=14 && cond!=15); // undefined/SVC
  assert(!(bytes&1)); // only multiples of 2 bytes
  if (jsjcGetBranchConditionalRelativeLength(bytes)==2 && !(options&JSJC_FORCE_4BYTE)) { // B<c>
    bytes -= 2; // because PC is ahead by 2
    DEBUG_JIT("B<%s> %s%d (addr 0x%04x)\n", &JSJAC_STRINGS[cond*3], (bytes>=0)?"+":"", (uint32_t)(bytes), jsjcGetByteCount()+bytes);
    int imm8 = (bytes>>1) & 255;
    jsjcEmit16((uint16_t)(0b1101000000000000 | (cond<<8) | imm8)); // conditional branch
    return 2;
  } else if (bytes>=-1048576 && bytes<(1048576-2)) { // B<c>.W
    // must pad out by 1 word because this is a double-length instruction - we just don't subtract 2 like we do for 2 byte instr
    DEBUG_JIT("B<%s>.W %s%d (addr 0x%04x)\n", &JSJAC_STRINGS[cond*3], (bytes>=0)?"+":"", (uint32_t)(bytes), jsjcGetByteCount()+bytes);
    int imm20 = (bytes>>1);
    int S = (imm20>>19) & 1;
    int J2 = (imm20>>18) & 1;
    int J1 = (imm20>>17) & 1;
    int imm6 = (imm20>>11) & 63;
    int imm11 = imm20 & 2047;
    jsjcEmit16((uint16_t)(0b1111000000000000 | (S<<10) | (cond<<6) | imm6)); // conditional branch
    jsjcEmit16((uint16_t)(0b1000000000000000 | (J1<<13) | (J2<<11) | imm11)); // conditional branch
    return 4;
  } else
    jsExceptionHere(JSET_ERROR, "JIT: B<> jump (%d) out of range", bytes);
  return 0;
}

#ifdef DEBUG_JIT_CALLS
void _jsjcCall(void *c, const char *name) {
#else
void jsjcCall(void *c) {
#endif
 /* if (((uint32_t)c) < 0x7FFFFF) { // BL + immediate(PC relative!)
    uint32_t v = ((uint32_t)c)>>1;
    jsjcEmit16((uint16_t)(0b1111000000000000 | ((v>>11)&0x7FF)));
    jsjcEmit16((uint16_t)(0b1111100000000000 | (v&0x7FF)));
  } else */{
    jsjcLiteral32(7, (uint32_t)(size_t)c); // save address to r7
#ifdef DEBUG_JIT_CALLS
    DEBUG_JIT("BLX r7 (%s)\n", name);
#else
    DEBUG_JIT("BLX r7\n");
#endif
    jsjcEmit16((uint16_t)(0b0100011110000000 | (7<<3))); // BL reg 7 - BROKEN?
  }

}

void jsjcMov(int regTo, int regFrom) {
  DEBUG_JIT("MOV r%d <- r%d\n", regTo, regFrom);
  assert(regTo>=0 && regTo<16);
  assert(regFrom>=0 && regFrom<16);
  jsjcEmit16((uint16_t)(0b0100011000000000 | ((regTo&8)?128:0) | (regFrom<<3) | (regTo&7)));
                        //        TFFFFTTT
}

void jsjcAdd(int regTo, int regFrom, int lit) {
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/ADD--immediate-
  DEBUG_JIT("ADD r%d <- r%d + #%d\n", regTo, regFrom, lit);
  assert(regTo>=0 && regTo<8);
  assert(regFrom>=0 && regFrom<8);
  assert(lit>=0 && lit<8);
  jsjcEmit16((uint16_t)(0b0001110000000000 | (lit<<6) | (regFrom<<3) | (regTo)));
}

// Move negated register
void jsjcMVN(int regTo, int regFrom) {
  DEBUG_JIT("MVNS r%d <- r%d\n", regTo, regFrom);
  assert(regTo>=0 && regTo<8);
  assert(regFrom>=0 && regFrom<8);
  jsjcEmit16((uint16_t)(0b0100001111000000 | (regFrom<<3) | (regTo)));
}

// regTo = regTo & regFrom
void jsjcAND(int regTo, int regFrom) {
  DEBUG_JIT("ANDS r%d <- r%d\n", regTo, regFrom);
  assert(regTo>=0 && regTo<8);
  assert(regFrom>=0 && regFrom<8);
  jsjcEmit16((uint16_t)(0b0100000000000000 | (regFrom<<3) | (regTo)));
}

void jsjcPush(int reg, JsjValueType type) {
  DEBUG_JIT("PUSH {r%d}   (%s => stack depth %d)\n", reg, jsjcGetTypeName(type), jit->stackDepth+1);
  if (jit->stackDepth>=JSJ_TYPE_STACK_SIZE) { // not enough space on type stack
    DEBUG_JIT("!!! not enough space on type stack - converting to JsVar\n");
    jsjcConvertToJsVar(reg, type);
    type = JSJVT_JSVAR;
  } else
    jit->typeStack[jit->stackDepth] = type;
  jit->stackDepth++;
  assert(reg>=0 && reg<8);
  jsjcEmit16((uint16_t)(0b1011010000000000 | (1<<reg)));
}

JsjValueType jsjcPop(int reg) {
  JsjValueType varType = jsjcGetTopType();
  jit->stackDepth--;
  DEBUG_JIT("POP {r%d}   (%s <= stack depth %d)\n", reg, jsjcGetTypeName(varType), jit->stackDepth);
  assert(reg>=0 && reg<8);
  jsjcEmit16((uint16_t)(0b1011110000000000 | (1<<reg)));
  return varType;
}

void jsjcAddSP(int amt) {
  assert((amt&3)==0 && amt>0 && amt<512);
  jit->stackDepth -= (amt>>2); // stack grows down -> negate
  DEBUG_JIT("ADD SP,SP,#%d   (stack depth now %d)\n", amt, jit->stackDepth);
  jsjcEmit16((uint16_t)(0b1011000000000000 | (amt>>2)));
}

void jsjcSubSP(int amt) {
  assert((amt&3)==0 && amt>0 && amt<512);
  jit->stackDepth += (amt>>2); // stack growsR down -> negate
  DEBUG_JIT("SUB SP,SP,#%d   (stack depth now %d)\n", amt, jit->stackDepth);
  jsjcEmit16((uint16_t)(0b1011000010000000 | (amt>>2)));
}

// LDR/STR reg,[regAddr,#offset] (regAddr can be SP). The LDR/STR encodings only differ in bit 11
static void jsjcLoadStoreImm(int reg, int regAddr, int offset, bool isLoad) {
  // https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/LDR--immediate-
  assert((offset&3)==0 && offset>=0);
  assert(reg<8);
  DEBUG_JIT("%s r%d,[r%d,#%d]\n", isLoad?"LDR":"STR", reg, regAddr, offset);
  uint16_t op;
  if (regAddr == JSJAR_SP) {
    assert(offset<1024);
    op = (uint16_t)(0b1001000000000000 | (reg<<8) | (offset>>2));
  } else {
    assert(regAddr<8);
    assert(offset<128);
    op = (uint16_t)(0b0110000000000000 | ((offset>>2)<<6) | (regAddr<<3) | reg);
  }
  jsjcEmit16(op | (isLoad ? 0x0800 : 0));
}

void jsjcLoadImm(int reg, int regAddr, int offset) {
  jsjcLoadStoreImm(reg, regAddr, offset, true);
}

void jsjcStoreImm(int reg, int regAddr, int offset) {
  jsjcLoadStoreImm(reg, regAddr, offset, false);
}

void jsjcPushAll() {
  DEBUG_JIT("PUSH {r4,r5,r6,r7,lr}\n");
  jsjcEmit16(0xb5f0);
}
void jsjcPopAllAndReturn() {
  DEBUG_JIT("POP {r4,r5,r6,r7,pc}\n");
  jsjcEmit16(0xbdf0);
}

/*void jsjcReturn() {
  DEBUG_JIT("BX LR\n");
  int reg = 14; // lr
  jsjcEmit16(0b0100011100000000 | (reg<<3));
}*/

// Execute code returned by jsjParseFunction
JsVar *jsjcCallFunction(JsVar *functionCode) {
  void *nativePtr = jsvGetFlatStringPointer(functionCode);
  if (!nativePtr) return 0;
  return jsnCallFunction(nativePtr+1/*thumb*/, JSWAT_JSVAR/*JS Variable as return type*/, NULL, NULL, 0);
}

#endif /* __thumb__ || __thumb2__ */
#endif /* ESPR_JIT */
