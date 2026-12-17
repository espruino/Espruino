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
 * JIT code generator for RISC-V RV32I (ESP32C3) - ilp32 ABI
 * Implements the interface in src/jsjitc.h
 *
 * The parser (jsjit.c) is written for ARM, so we map its model:
 *
 *  - Registers: r0..r3 -> a0..a3 (arguments/return value, clobbered by calls
 *    like on ARM), r4..r7 -> s2..s5 (preserved by calls). s1 holds the data
 *    area base address (passed in a0 when the code is called), t0/t1 are scratch.
 *  - Stack: sp must stay 16 byte aligned, so we reserve JSJRV_STACK_WORDS
 *    words in the frame and push/pop with SW/LW. Stack item i is at
 *    sp + 4*(JSJRV_STACK_WORDS-1-i), so like on ARM the stack grows down and
 *    'SP' (top item) + 4 is the item before. The stack depth is known at
 *    compile time (jit->stackDepth).
 *  - Calls: a 5th argument is passed on the stack on ARM ([SP]), so we load
 *    the top stack item into a4 before every call.
 *  - Flags: RISC-V has no condition flags, so jsjcCompareImm puts reg-literal
 *    in t0 and jsjcBranchConditionalRelative tests t0.
 *  - Only 32 bit instructions are emitted, so every instruction is 4 bytes and
 *    JSJC_FORCE_4BYTE branches are 4 bytes unless they are out of range.
 *  - Literals are built with LUI/ADDI. Strings go in a separate data area
 *    addressed via s1, as code blocks get moved around while parsing.
 *
 * Output of jsjcStop (flat string, see jsjitc.c): [code length (4 bytes)][code][data]
 * jsjcCallFunction runs it in place (internal RAM is also mapped on the instruction bus).
 * ----------------------------------------------------------------------------
 */
#ifdef ESPR_JIT
#if defined(ESP32) && defined(__riscv)

#if __riscv_xlen!=32
#error "jsjitc_riscv.c needs RV32"
#endif

#include "jsjitc.h"
#include "jsinteractive.h"
#include "jsflags.h"
#include "esp_memory_utils.h"
#include "sdkconfig.h"

#define JSJ_MIN_FREE_STACK 2048 // C stack we need left before running JIT code

#if CONFIG_IDF_TARGET_ESP32C3 && CONFIG_ESP_SYSTEM_MEMPROT_FEATURE
#if CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK
#error "JIT on ESP32-C3 with memory protection needs CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK=n"
#endif
/* Memory protection makes internal SRAM above the I/D split line (the heap, so also the
JsVars) writable on the data bus but not executable on the instruction bus. It isn't
locked, so we allow execution there only while JIT code runs */
#include "esp_memprot.h"
#include "esp_private/esp_memprot_internal.h"
#define JSJRV_EXEC_WINDOW
#endif

#define JSJRV_STACK_WORDS 64 // max items on the JIT stack
#define JSJRV_FRAME_SIZE (JSJRV_STACK_WORDS*4 + 32) // + ra,s1..s5 save area at the top of the frame (keeps sp 16 byte aligned)
#define JSJRV_DATA_REG RV_S1 // holds the address of the data area
#define JSJRV_CMP_REG RV_T0 // holds result of jsjcCompareImm

// ------------------------------------------------------------
// Registers
#define RV_ZERO 0  // always 0
#define RV_RA   1  // return address
#define RV_SP   2  // stack pointer
#define RV_T0   5  // scratch (call address, compare result)
#define RV_T1   6  // scratch (large immediates)
#define RV_S1   9  // preserved by calls
#define RV_A0   10 // first argument / return value
#define RV_A4   14 // fifth argument
#define RV_S2   18 // preserved by calls (s2..s5 = x18..x21)

#define RV_RD(r)  (((uint32_t)(r)&31)<<7)
#define RV_RS1(r) (((uint32_t)(r)&31)<<15)
#define RV_RS2(r) (((uint32_t)(r)&31)<<20)
#define RV_F3(f)  (((uint32_t)(f)&7)<<12)
#define RV_IMM12(i) (((uint32_t)(i)&0xFFF)<<20)

// ---------------------------------------------------------- R-type: rd = rs1 op rs2
static inline uint32_t rvADD(int rd, int rs1, int rs2) { return 0x00000033 | RV_RD(rd) | RV_RS1(rs1) | RV_RS2(rs2); }
static inline uint32_t rvSUB(int rd, int rs1, int rs2) { return 0x40000033 | RV_RD(rd) | RV_RS1(rs1) | RV_RS2(rs2); }
static inline uint32_t rvAND(int rd, int rs1, int rs2) { return 0x00007033 | RV_RD(rd) | RV_RS1(rs1) | RV_RS2(rs2); }

// ---------------------------------------------------------- I-type: imm -2048..2047
static inline uint32_t rvADDI(int rd, int rs1, int imm) { return 0x00000013 | RV_RD(rd) | RV_RS1(rs1) | RV_IMM12(imm); }
static inline uint32_t rvXORI(int rd, int rs1, int imm) { return 0x00004013 | RV_RD(rd) | RV_RS1(rs1) | RV_IMM12(imm); }
static inline uint32_t rvMV(int rd, int rs1)            { return rvADDI(rd, rs1, 0); }
static inline uint32_t rvLW(int rd, int rs1, int imm)   { return 0x00002003 | RV_RD(rd) | RV_RS1(rs1) | RV_IMM12(imm); }
static inline uint32_t rvJALR(int rd, int rs1, int imm) { return 0x00000067 | RV_RD(rd) | RV_RS1(rs1) | RV_IMM12(imm); }
static inline uint32_t rvRET()                          { return rvJALR(RV_ZERO, RV_RA, 0); }

// ---------------------------------------------------------- S-type: mem[rs1+imm] = rs2, imm -2048..2047
static inline uint32_t rvSW(int rs2, int rs1, int imm)  { return 0x00002023 | RV_RS1(rs1) | RV_RS2(rs2) | (((uint32_t)imm&0xFE0)<<20) | (((uint32_t)imm&0x1F)<<7); }

// ---------------------------------------------------------- U-type: rd = imm20<<12
static inline uint32_t rvLUI(int rd, uint32_t imm20)    { return 0x00000037 | RV_RD(rd) | ((imm20&0xFFFFF)<<12); }

// ---------------------------------------------------------- jumps/branches (offset = target - pc)
/// JAL rd, offset - offset -1048576..1048574, even
static inline uint32_t rvJAL(int rd, int offset) {
  uint32_t o = (uint32_t)offset;
  return 0x0000006F | RV_RD(rd) | ((o&0x100000)<<11) | ((o&0x7FE)<<20) | ((o&0x800)<<9) | (o&0xFF000);
}
/// B<cond> rs1, rs2, offset - offset -4096..4094, even. funct3: BEQ=0 BNE=1 BLT=4 BGE=5
static inline uint32_t rvBranch(int funct3, int rs1, int rs2, int offset) {
  uint32_t o = (uint32_t)offset;
  return 0x00000063 | RV_F3(funct3) | RV_RS1(rs1) | RV_RS2(rs2) | ((o&0x1000)<<19) | ((o&0x7E0)<<20) | ((o&0x1E)<<7) | ((o&0x800)>>4);
}
#define RV_BEQ 0
#define RV_BNE 1
#define RV_BLT 4
#define RV_BGE 5

// ------------------------------------------------------------

// ARM register number (r0..r7) -> RISC-V register
static int jsjcRvReg(int reg) {
  assert(reg>=0 && reg<8);
  return (reg<4) ? (RV_A0+reg) : (RV_S2+reg-4);
}

// Offset from sp of the given stack item (0 = first pushed)
static int jsjcRvStackOffset(int item) {
  return 4*(JSJRV_STACK_WORDS-1-item);
}

static void jsjcEmit32(uint32_t insn) {
  jsvStringIteratorAppend(&jit->codeIt, (char)(insn&0xFF));
  jsvStringIteratorAppend(&jit->codeIt, (char)((insn>>8)&0xFF));
  jsvStringIteratorAppend(&jit->codeIt, (char)((insn>>16)&0xFF));
  jsvStringIteratorAppend(&jit->codeIt, (char)((insn>>24)&0xFF));
}

// Load a 32 bit literal into a RISC-V register
static void jsjcRvLiteral32(int rd, uint32_t data) {
  int32_t v = (int32_t)data;
  if (v>=-2048 && v<2048) {
    jsjcEmit32(rvADDI(rd, RV_ZERO, v));
  } else {
    uint32_t hi = (data+0x800)>>12;
    int lo = (int)(data - (hi<<12)); // -2048..2047
    jsjcEmit32(rvLUI(rd, hi));
    if (lo) jsjcEmit32(rvADDI(rd, rd, lo));
  }
}

// rd = rs + imm
static void jsjcRvAddImm(int rd, int rs, int imm) {
  if (imm>=-2048 && imm<2048) {
    jsjcEmit32(rvADDI(rd, rs, imm));
  } else {
    jsjcRvLiteral32(RV_T1, (uint32_t)imm);
    jsjcEmit32(rvADD(rd, rs, RV_T1));
  }
}

void jsjcLiteral8(int reg, uint8_t data) {
  DEBUG_JIT("LI x%d,#%d\n", jsjcRvReg(reg), data);
  jsjcEmit32(rvADDI(jsjcRvReg(reg), RV_ZERO, data));
}

void jsjcLiteral16(int reg, bool hi16, uint16_t data) {
  if (hi16) { // not used by jsjit.c
    jsExceptionHere(JSET_ERROR, "JIT: jsjcLiteral16 hi16 not implemented");
    return;
  }
  jsjcLiteral32(reg, data);
}

void jsjcLiteral32(int reg, uint32_t data) {
  DEBUG_JIT("LI x%d,#0x%08x\n", jsjcRvReg(reg), data);
  jsjcRvLiteral32(jsjcRvReg(reg), data);
}

#ifdef DEBUG_JIT_CALLS
void _jsjcCall(void *c, const char *name) {
#else
void jsjcCall(void *c) {
#endif
  DEBUG_JIT("LI t0,#0x%08x\n", (uint32_t)(size_t)c);
  jsjcRvLiteral32(RV_T0, (uint32_t)(size_t)c);
  if (jit->stackDepth>0) { // ARM passes a 5th argument at [SP] - we pass it in a4
    DEBUG_JIT("LW a4,%d(sp)   (5th arg)\n", jsjcRvStackOffset(jit->stackDepth-1));
    jsjcEmit32(rvLW(RV_A4, RV_SP, jsjcRvStackOffset(jit->stackDepth-1)));
  }
#ifdef DEBUG_JIT_CALLS
  DEBUG_JIT("JALR ra,t0 (%s)\n", name);
#else
  DEBUG_JIT("JALR ra,t0\n");
#endif
  jsjcEmit32(rvJALR(RV_RA, RV_T0, 0));
}

// Store a string of data and put the address in a register. Returns the length
int jsjcLiteralString(int reg, JsVar *str, bool nullTerminate) {
  int len = (int)jsvGetStringLength(str);
  int offset = (int)jsvGetStringLength(jit->data);
  jsvAppendStringVarComplete(jit->data, str);
  if (nullTerminate) jsvAppendCharacter(jit->data, 0);
  DEBUG_JIT("ADDI x%d,s1,#%d (string %q)\n", jsjcRvReg(reg), offset, str);
  jsjcRvAddImm(jsjcRvReg(reg), JSJRV_DATA_REG, offset);
  return len;
}

// Compare a register with a literal. jsjcBranchConditionalRelative can then be called
void jsjcCompareImm(int reg, int literal) {
  // No flags on RISC-V, so we store reg-literal in t0 and test that when branching
  DEBUG_JIT("ADDI t0,x%d,#%d\n", jsjcRvReg(reg), -literal);
  jsjcRvAddImm(JSJRV_CMP_REG, jsjcRvReg(reg), -literal);
}

// Get length of jsjcBranchRelative in bytes
int jsjcGetBranchRelativeLength(int bytes) {
  return 4; // JAL
}

// Jump a number of bytes forward or back (from the end of this instruction), return number of bytes used for op
int jsjcBranchRelative(int bytes, JsjsEmitOptions options) {
  DEBUG_JIT("J %s%d (addr 0x%04x)\n", (bytes>=0)?"+":"", bytes, jsjcGetByteCount()+4+bytes);
  // JAL: target = pc + offset
  if (bytes+4<-1048576 || bytes+4>=1048576) {
    jsExceptionHere(JSET_ERROR, "JIT: J jump (%d) out of range", bytes);
    return 0;
  }
  jsjcEmit32(rvJAL(RV_ZERO, bytes+4));
  return 4;
}

// Get length of jsjcBranchConditionalRelative in bytes
int jsjcGetBranchConditionalRelativeLength(int bytes) {
  // short: B<c> t0,zero (4 bytes), long: B<!c> t0,zero over a JAL (8 bytes)
  if (bytes+4<-4096 || bytes+4>=4096) return 8;
  return 4;
}

static int jsjcRvBranchFunct3(JsjAsmCondition cond, bool invert) {
  switch (cond) {
    case JSJAC_EQ: return invert ? RV_BNE : RV_BEQ;
    case JSJAC_NE: return invert ? RV_BEQ : RV_BNE;
    case JSJAC_MI:
    case JSJAC_LT: return invert ? RV_BGE : RV_BLT;
    case JSJAC_PL:
    case JSJAC_GE: return invert ? RV_BLT : RV_BGE;
    default:
      jsExceptionHere(JSET_ERROR, "JIT: branch condition %d not implemented", cond);
      return RV_BEQ;
  }
}

// Jump a number of bytes forward or back (from the end of this instruction), based on jsjcCompareImm, return number of bytes used for op
int jsjcBranchConditionalRelative(JsjAsmCondition cond, int bytes, JsjsEmitOptions options) {
  if (jsjcGetBranchConditionalRelativeLength(bytes)==4) {
    DEBUG_JIT("B%s t0,%s%d (addr 0x%04x)\n", &JSJAC_STRING[cond*3], (bytes>=0)?"+":"", bytes, jsjcGetByteCount()+4+bytes);
    jsjcEmit32(rvBranch(jsjcRvBranchFunct3(cond, false), JSJRV_CMP_REG, RV_ZERO, bytes+4)); // target = pc + offset
    return 4;
  }
  /* jsjit.c expects JSJC_FORCE_4BYTE branches to be 4 bytes long. Forward branches
  are only used to jump over code (so 'bytes' is from the real end of the op) but
  backward ones are calculated from the start of the op + 4, so the JAL (which is
  at the start of the op + 4) jumps by 'bytes' */
  int offset = ((options&JSJC_FORCE_4BYTE) && bytes<0) ? bytes : bytes+4;
  DEBUG_JIT("B!%s t0,+8; J %s%d\n", &JSJAC_STRING[cond*3], (offset>=0)?"+":"", offset);
  if (offset<-1048576 || offset>=1048576) {
    jsExceptionHere(JSET_ERROR, "JIT: B<> jump (%d) out of range", bytes);
    return 0;
  }
  jsjcEmit32(rvBranch(jsjcRvBranchFunct3(cond, true), JSJRV_CMP_REG, RV_ZERO, 8)); // if the inverted condition is true skip the JAL
  jsjcEmit32(rvJAL(RV_ZERO, offset));
  return 8;
}

void jsjcMov(int regTo, int regFrom) {
  if (regFrom == JSJAR_SP) { // address of the top stack item
    int offset = 4*(JSJRV_STACK_WORDS-jit->stackDepth);
    DEBUG_JIT("ADDI x%d,sp,#%d   (SP)\n", jsjcRvReg(regTo), offset);
    jsjcRvAddImm(jsjcRvReg(regTo), RV_SP, offset);
    return;
  }
  DEBUG_JIT("MV x%d,x%d\n", jsjcRvReg(regTo), jsjcRvReg(regFrom));
  jsjcEmit32(rvMV(jsjcRvReg(regTo), jsjcRvReg(regFrom)));
}

void jsjcAdd(int regTo, int regFrom, int lit) {
  DEBUG_JIT("ADDI x%d,x%d,#%d\n", jsjcRvReg(regTo), jsjcRvReg(regFrom), lit);
  jsjcRvAddImm(jsjcRvReg(regTo), jsjcRvReg(regFrom), lit);
}

// Move negated register
void jsjcMVN(int regTo, int regFrom) {
  DEBUG_JIT("XORI x%d,x%d,-1\n", jsjcRvReg(regTo), jsjcRvReg(regFrom));
  jsjcEmit32(rvXORI(jsjcRvReg(regTo), jsjcRvReg(regFrom), -1));
}

// regTo = regTo & regFrom
void jsjcAND(int regTo, int regFrom) {
  DEBUG_JIT("AND x%d,x%d,x%d\n", jsjcRvReg(regTo), jsjcRvReg(regTo), jsjcRvReg(regFrom));
  jsjcEmit32(rvAND(jsjcRvReg(regTo), jsjcRvReg(regTo), jsjcRvReg(regFrom)));
}

void jsjcPush(int reg, JsjValueType type) {
  DEBUG_JIT("SW x%d,%d(sp)   (%s => stack depth %d)\n", jsjcRvReg(reg), jsjcRvStackOffset(jit->stackDepth), jsjcGetTypeName(type), jit->stackDepth+1);
  if (jit->stackDepth>=JSJRV_STACK_WORDS) {
    jsExceptionHere(JSET_ERROR, "JIT: too many items on stack");
    return;
  }
  if (jit->stackDepth>=JSJ_TYPE_STACK_SIZE) { // not enough space on type stack
    jsjcConvertToJsVar(reg, type);
    type = JSJVT_JSVAR;
  } else
    jit->typeStack[jit->stackDepth] = type;
  jsjcEmit32(rvSW(jsjcRvReg(reg), RV_SP, jsjcRvStackOffset(jit->stackDepth)));
  jit->stackDepth++;
}

JsjValueType jsjcPop(int reg) {
  JsjValueType varType = jsjcGetTopType();
  if (jit->stackDepth==0) {
    jsExceptionHere(JSET_ERROR, "JIT: stack underflow");
    return varType;
  }
  jit->stackDepth--;
  DEBUG_JIT("LW x%d,%d(sp)   (%s <= stack depth %d)\n", jsjcRvReg(reg), jsjcRvStackOffset(jit->stackDepth), jsjcGetTypeName(varType), jit->stackDepth);
  jsjcEmit32(rvLW(jsjcRvReg(reg), RV_SP, jsjcRvStackOffset(jit->stackDepth)));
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
    offset += 4*(JSJRV_STACK_WORDS-jit->stackDepth);
    regAddr = RV_SP;
  } else
    regAddr = jsjcRvReg(regAddr);
  DEBUG_JIT("LW x%d,%d(x%d)\n", jsjcRvReg(reg), offset, regAddr);
  jsjcEmit32(rvLW(jsjcRvReg(reg), regAddr, offset));
}

// mem[regAddr + offset] = reg
void jsjcStoreImm(int reg, int regAddr, int offset) {
  assert((offset&3)==0 && offset>=0);
  if (regAddr == JSJAR_SP) {
    offset += 4*(JSJRV_STACK_WORDS-jit->stackDepth);
    regAddr = RV_SP;
  } else
    regAddr = jsjcRvReg(regAddr);
  DEBUG_JIT("SW x%d,%d(x%d)\n", jsjcRvReg(reg), offset, regAddr);
  jsjcEmit32(rvSW(jsjcRvReg(reg), regAddr, offset));
}

// Function start: allocate the frame, save ra/s1..s5 and put the data area address (a0) in s1
void jsjcPushAll() {
  DEBUG_JIT("ADDI sp,sp,#-%d; SW ra,s1..s5; MV s1,a0\n", JSJRV_FRAME_SIZE);
  jsjcEmit32(rvADDI(RV_SP, RV_SP, -JSJRV_FRAME_SIZE));
  jsjcEmit32(rvSW(RV_RA, RV_SP, JSJRV_FRAME_SIZE-4));
  jsjcEmit32(rvSW(RV_S1, RV_SP, JSJRV_FRAME_SIZE-8));
  for (int i=0;i<4;i++)
    jsjcEmit32(rvSW(RV_S2+i, RV_SP, JSJRV_FRAME_SIZE-12-4*i));
  jsjcEmit32(rvMV(JSJRV_DATA_REG, RV_A0));
}

// Function end. Return value is already in r0 (a0)
void jsjcPopAllAndReturn() {
  DEBUG_JIT("LW ra,s1..s5; ADDI sp,sp,#%d; RET\n", JSJRV_FRAME_SIZE);
  jsjcEmit32(rvLW(RV_RA, RV_SP, JSJRV_FRAME_SIZE-4));
  jsjcEmit32(rvLW(RV_S1, RV_SP, JSJRV_FRAME_SIZE-8));
  for (int i=0;i<4;i++)
    jsjcEmit32(rvLW(RV_S2+i, RV_SP, JSJRV_FRAME_SIZE-12-4*i));
  jsjcEmit32(rvADDI(RV_SP, RV_SP, JSJRV_FRAME_SIZE));
  jsjcEmit32(rvRET());
}

/// Call JIT code (on C3 with memory protection, allow execution from the heap while it runs)
static JsVar *jsjcRiscvRun(JsVar *(*fn)(unsigned char *), unsigned char *data) {
#ifdef JSJRV_EXEC_WINDOW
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

/// Execute code created by jsjcStop. It's always in internal RAM, which is mapped on the data and the instruction bus at a fixed offset, so we run it where it is
JsVar *jsjcCallFunction(JsVar *functionCode) {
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
  if ((codeLen&3) || 4+codeLen > len || !esp_ptr_in_diram_dram(p) || !esp_ptr_in_diram_dram(p+len-1)) {
    jsExceptionHere(JSET_ERROR, "JIT: code not in internal RAM");
    return 0;
  }
  __asm__ __volatile__("fence\n fence.i" ::: "memory");
  JsVar *(*fn)(unsigned char *) = (JsVar *(*)(unsigned char *))esp_ptr_diram_dram_to_iram(p+4);
  return jsjcRiscvRun(fn, p+4+codeLen);
}

#endif /* ESP32 && __riscv */
#endif /* ESPR_JIT */
