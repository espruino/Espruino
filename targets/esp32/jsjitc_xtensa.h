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
 * Instruction encoders. Each returns the 24 bit instruction word, which is
 * stored little-endian (3 bytes). Only needs stdint.h, so it can also be
 * compiled on the host to check encodings with xtensa-esp32-elf-objdump.
 *
 * Field layout (Xtensa ISA, little-endian):
 *   23..20 op2 | 19..16 op1 | 15..12 r | 11..8 s | 7..4 t | 3..0 op0
 * ----------------------------------------------------------------------------
 */
#ifdef ESPR_JIT_XTENSA
#ifndef JSJITC_XTENSA_H_
#define JSJITC_XTENSA_H_

#include <stdint.h>

// Address registers
#define XT_A0  0  // return address
#define XT_A1  1  // stack pointer
#define XT_A2  2  // first argument / return value (callee side)
#define XT_A8  8  // scratch, clobbered by CALLX8 (holds call address)
#define XT_A9  9  // scratch, clobbered by CALLX8 (holds compare result)
#define XT_A10 10 // first argument / return value for CALLX8 (caller side)
#define XT_A14 14 // fifth argument for CALLX8

#define XT_R(r)  (((uint32_t)(r)&15)<<12)
#define XT_S(s)  (((uint32_t)(s)&15)<<8)
#define XT_T(t)  (((uint32_t)(t)&15)<<4)

// ---------------------------------------------------------- RRR: ar = as op at
static inline uint32_t xtADD(int ar, int as, int at)  { return 0x800000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtSUB(int ar, int as, int at)  { return 0xC00000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtAND(int ar, int as, int at)  { return 0x100000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtOR(int ar, int as, int at)   { return 0x200000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtXOR(int ar, int as, int at)  { return 0x300000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtMULL(int ar, int as, int at) { return 0x820000 | XT_R(ar) | XT_S(as) | XT_T(at); }
static inline uint32_t xtNEG(int ar, int at)          { return 0x600000 | XT_R(ar) | XT_T(at); }
static inline uint32_t xtMOV(int ar, int as)          { return xtOR(ar, as, as); } // MOV = OR ar,as,as
static inline uint32_t xtNOP()                        { return 0x0020F0; }
// Shifts: shift amount register SAR is set first with SSL/SSR
static inline uint32_t xtSSL(int as)                  { return 0x401000 | XT_S(as); } // SAR = 32-as[4:0]
static inline uint32_t xtSSR(int as)                  { return 0x400000 | XT_S(as); } // SAR = as[4:0]
static inline uint32_t xtSLL(int ar, int as)          { return 0xA10000 | XT_R(ar) | XT_S(as); } // ar = as << (32-SAR)
static inline uint32_t xtSRL(int ar, int at)          { return 0x910000 | XT_R(ar) | XT_T(at); } // ar = at >>> SAR
static inline uint32_t xtSRA(int ar, int at)          { return 0xB10000 | XT_R(ar) | XT_T(at); } // ar = at >> SAR

// ---------------------------------------------------------- calls/returns
static inline uint32_t xtCALLX8(int as)               { return 0x0000E0 | XT_S(as); }
static inline uint32_t xtJX(int as)                   { return 0x0000A0 | XT_S(as); }
static inline uint32_t xtRETW()                       { return 0x000090; }
/// ENTRY as, frameSize - frameSize in bytes, multiple of 8, 0..32760
static inline uint32_t xtENTRY(int as, int frameSize) { return 0x000036 | XT_S(as) | ((uint32_t)((frameSize>>3)&0xFFF)<<12); }

// ---------------------------------------------------------- RRI8: loads/stores/immediates
/// MOVI at, imm - imm -2048..2047
static inline uint32_t xtMOVI(int at, int imm)        { return 0x00A002 | XT_T(at) | (((uint32_t)imm&0xF00)) | (((uint32_t)imm&0xFF)<<16); }
/// ADDI at, as, imm - imm -128..127
static inline uint32_t xtADDI(int at, int as, int imm){ return 0x00C002 | XT_T(at) | XT_S(as) | (((uint32_t)imm&0xFF)<<16); }
/// ADDMI at, as, imm - imm -32768..32512, multiple of 256
static inline uint32_t xtADDMI(int at, int as, int imm){ return 0x00D002 | XT_T(at) | XT_S(as) | (((uint32_t)(imm>>8)&0xFF)<<16); }
/// L32I at, as, offset - offset 0..1020, multiple of 4
static inline uint32_t xtL32I(int at, int as, int offset) { return 0x002002 | XT_T(at) | XT_S(as) | (((uint32_t)(offset>>2)&0xFF)<<16); }
/// S32I at, as, offset - offset 0..1020, multiple of 4
static inline uint32_t xtS32I(int at, int as, int offset) { return 0x006002 | XT_T(at) | XT_S(as) | (((uint32_t)(offset>>2)&0xFF)<<16); }

// ---------------------------------------------------------- RI16: L32R
/** L32R at, literal - wordOffset = (literalAddr - ((pc+3)&~3)) >> 2,
 * must be negative (-65536..-1): the literal must be *before* the instruction */
static inline uint32_t xtL32R(int at, int wordOffset) { return 0x000001 | XT_T(at) | (((uint32_t)wordOffset&0xFFFF)<<8); }

// ---------------------------------------------------------- branches (offset = target - (pc+4))
/// J offset - offset -131072..131071
static inline uint32_t xtJ(int offset)                { return 0x000006 | (((uint32_t)offset&0x3FFFF)<<6); }
/// BEQZ/BNEZ/BLTZ/BGEZ as, offset - offset -2048..2047
static inline uint32_t xtBEQZ(int as, int offset)     { return 0x000016 | XT_S(as) | (((uint32_t)offset&0xFFF)<<12); }
static inline uint32_t xtBNEZ(int as, int offset)     { return 0x000056 | XT_S(as) | (((uint32_t)offset&0xFFF)<<12); }
static inline uint32_t xtBLTZ(int as, int offset)     { return 0x000096 | XT_S(as) | (((uint32_t)offset&0xFFF)<<12); }
static inline uint32_t xtBGEZ(int as, int offset)     { return 0x0000D6 | XT_S(as) | (((uint32_t)offset&0xFFF)<<12); }
/// BEQ/BNE/BLT/BGE as, at, offset - offset -128..127
static inline uint32_t xtBEQ(int as, int at, int offset) { return 0x001007 | XT_S(as) | XT_T(at) | (((uint32_t)offset&0xFF)<<16); }
static inline uint32_t xtBNE(int as, int at, int offset) { return 0x009007 | XT_S(as) | XT_T(at) | (((uint32_t)offset&0xFF)<<16); }
static inline uint32_t xtBLT(int as, int at, int offset) { return 0x002007 | XT_S(as) | XT_T(at) | (((uint32_t)offset&0xFF)<<16); }
static inline uint32_t xtBGE(int as, int at, int offset) { return 0x00A007 | XT_S(as) | XT_T(at) | (((uint32_t)offset&0xFF)<<16); }

#endif /* JSJITC_XTENSA_H_ */
#endif /* ESPR_JIT_XTENSA */
