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
 * Instruction encoders. Each returns the 32 bit instruction word (stored
 * little-endian). Only 32 bit instructions are used (no 'C' extension), so
 * all instructions are 4 bytes. Only needs stdint.h, so it can also be
 * compiled on the host to check encodings with riscv32-esp-elf-objdump.
 * ----------------------------------------------------------------------------
 */
#ifdef ESPR_JIT_RISCV
#ifndef JSJITC_RISCV_H_
#define JSJITC_RISCV_H_

#include <stdint.h>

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

#endif /* JSJITC_RISCV_H_ */
#endif /* ESPR_JIT_RISCV */
