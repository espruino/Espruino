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
 * Recursive descent JIT
 * ----------------------------------------------------------------------------
 */
#ifdef ESPR_JIT
#ifndef JSJITC_H_
#define JSJITC_H_

#include "jsutils.h"
#include "jsjit.h"
#include "jsvariterator.h"

#ifdef ESPR_SAVE_ON_FLASH_JIT
#define DEBUG_JIT(...) {}
// Write debug info to the console IF we're in the 'emit' phase
#define DEBUG_JIT_EMIT(...) {}
#else
// Write debug info to the console
#define DEBUG_JIT jsjcDebugPrintf
// Write debug info to the console IF we're in the 'emit' phase
#define DEBUG_JIT_EMIT if (jit->phase == JSJP_EMIT) jsjcDebugPrintf
// Called to print debug info - best to use DEBUG_JIT so we can disable debug lines for final compiles though
void jsjcDebugPrintf(const char *fmt, ...);
#endif

#define JSJ_TYPE_STACK_SIZE 64 // Most amount of types stored on stack

typedef enum {
  JSJVT_UNDEFINED,
  JSJVT_BOOL,
  JSJVT_INT,
  JSJVT_JSVAR,        ///< A JsVar
  JSJVT_JSVAR_NO_NAME, ///< A JsVar, and we know it's not a name so it doesn't need SkipName
  JSJVT_INT_VAR       ///< JSJVT_INT_VAR+n: an int read from int variable n (so we can assign to it). jsjcPop/jsjcGetTopType report this as JSJVT_INT
} PACKED_FLAGS JsjValueType;

#define JSJVT_NEEDS_UNLOCK(t) (((t)==JSJVT_JSVAR) || ((t)==JSJVT_JSVAR_NO_NAME))

typedef enum {
  JSJAC_EQ, // Equal / equals zero
  JSJAC_NE, // Not equal
  JSJAC_CS, // Carry set / unsigned higher or same
  JSJAC_CC, // Carry clear / unsigned lower
  JSJAC_MI, // Minus / negative
  JSJAC_PL, // Plus / positive or zero
  JSJAC_VS, // Overflow
  JSJAC_VC, // No overflow
  JSJAC_HI, // Unsigned higher
  JSJAC_LI, // Unsigned lower or same
  JSJAC_GE, // 10 - Signed greater than or equal
  JSJAC_LT, // 11 - Signed less than
  JSJAC_GT, // 12 - Signed greater than
  JSJAC_LE, // 13 - Signed less than or equal
  JSJAC_AL, // 14 - Always
  JSJAC_SVC // 15 - SVC control - https://developer.arm.com/documentation/ddi0308/d/Thumb-Instructions/Alphabetical-list-of-Thumb-instructions/B
} JsjAsmCondition;
#define JSJAC_STRING "EQ\0NE\0CS\0CC\0MI\0PL\0VS\0VC\0HI\0LI\0GE\0LT\0GT\0LE\0AL"

typedef enum {
  JSJAR_r0,
  JSJAR_r1,
  JSJAR_r2,
  // ...
  JSJAR_SP = 13,
  JSJAR_LR = 14,
  JSJAR_PC = 15,
} JsjAsmReg;

typedef enum {
  JSJP_UNKNOWN,
  JSJP_SCAN, /// scan for variables used
  JSJP_EMIT  /// emit code
} JsjPhase;


typedef struct {
  /// Which compilation phase are we in?
  JsjPhase phase;
  /// The ARM Thumb-2 code we're in the process of creating
  JsVar *code;
  /// An iterator to increase write speed for code
  JsvStringIterator codeIt;
  /// The last 16 bits we are due to write to codeIt (for peephole optimisations)
  uint16_t lastCode;
  // Does lastCode contain any data? (do we have stuff we need to flush with jsjcFlushCode)
  bool hasLastCode;
  /// The ARM Thumb-2 variable init code block (this goes right at the start of our function)
  JsVar *initCode;
  /// How many blocks deep are we? blockCount=0 means we're writing to the 'code' var
  int blockCount;
  /// An Object mapping var name -> index on the stack (index can also include some flags - see jsjFactorIDAndUnLock)
  JsVar *vars;
  /// How many words (not bytes) are on the stack reserved for variables?
  int varCount;
  /// How many of the variables are ints (stored as raw ints at the bottom of the variable stack - see jsjScanEnd)
  int intVarCount;
  /// SCAN phase: how many conditional blocks (if/loops) deep are we? Used to decide which vars can be ints
  int regionDepth;
  /// SCAN phase: entry in 'vars' for an ID that's about to be assigned to (set in jsjFactorIDAndUnLock)
  JsVar *scanAssignVar;
  /// How much stuff has been pushed on the stack so far? (including variables)
  int stackDepth;
  /// For each item on the stack, we store its type
  JsjValueType typeStack[JSJ_TYPE_STACK_SIZE];
  /// A bit mask of registers that are currently in use (r4..r7) - see jsjcClaimFreeReg jsjcReturnFreeReg
  uint8_t regsInUse;
  /// Xtensa/RISC-V: literals and strings are stored here, not in the code (0 on ARM)
  JsVar *data;
} JsjInfo;

// JIT state
extern JsjInfo *jit;

typedef enum {
  JSJC_NONE = 0,        ///< emit normally
  JSJC_FORCE_4BYTE = 1  ///< create 4 byte instruction even if 2 byte would have done
} JsjsEmitOptions;

// Get the name of a JsjValueType (for debug output)
const char *jsjcGetTypeName(JsjValueType t);
// Write any code held back for peephole optimisations (ARM only - does nothing on other CPUs)
void jsjcFlushCode();
// Called before start of JIT output (give this a pointer to JsjInfo on the stack)
void jsjcStart(JsjInfo *_jit);
// Called when JIT output stops
JsVar *jsjcStop();
// Called before start of a block of code. Returns the old code jsVar that should be passed into jsjcStopBlock. Ignored unless in JSJP_EMIT phase
JsVar *jsjcStartBlock();
// Called to start writing to 'init code' (which is inserted before everything else). Returns the old code jsVar that should be passed into jsjcStopBlock
JsVar *jsjcStartInitCodeBlock();
// Called when JIT output stops, pass it the return value from jsjcStartBlock. Returns the code parsed in the block. Ignored unless in JSJP_EMIT phase
JsVar *jsjcStopBlock(JsVar *oldBlock);
// Emit a whole block of code
void jsjcEmitBlock(JsVar *block);
// Get what byte we're at in our code
int jsjcGetByteCount();

// Add 8 bit literal
void jsjcLiteral8(int reg, uint8_t data);
// Add 16 bit literal
void jsjcLiteral16(int reg, bool hi16, uint16_t data);
// Add 32 bit literal
void jsjcLiteral32(int reg, uint32_t data);
// Add 64 bit literal in reg,reg+1
void jsjcLiteral64(int reg, uint64_t data);
// Call a function
#ifdef DEBUG_JIT_CALLS
void _jsjcCall(void *c, const char *name);
#define jsjcCall(c) _jsjcCall(c, ESPR_STRINGIFY(c))
#else
void jsjcCall(void *c);
#endif
// Store a string of data and put the address in a register. Returns the length
int jsjcLiteralString(int reg, JsVar *str, bool nullTerminate);
// Compare a register with a literal. jsjcBranchConditionalRelative can then be called
void jsjcCompareImm(int reg, int literal);
// Get length of jsjcBranchRelative in bytes
int jsjcGetBranchRelativeLength(int bytes);
// Jump a number of bytes forward or back, return number of bytes used for op
int jsjcBranchRelative(int bytes, JsjsEmitOptions options);
// Get length of jsjcBranchConditionalRelative in bytes
int jsjcGetBranchConditionalRelativeLength(int bytes);
// Jump a number of bytes forward or back, based on condition flags, return number of bytes used for op
int jsjcBranchConditionalRelative(JsjAsmCondition cond, int bytes, JsjsEmitOptions options);
// Move one register to another
void jsjcMov(int regTo, int regFrom);
// Add a literal to a number
void jsjcAdd(int regTo, int regFrom, int lit);
// Move negated register
void jsjcMVN(int regTo, int regFrom);
// regTo = regTo & regFrom
void jsjcAND(int regTo, int regFrom);
// Convert the var type in the given reg to a JsVar
JsjValueType jsjcConvertToJsVar(int reg, JsjValueType varType);
// Push a register onto the stack
void jsjcPush(int reg, JsjValueType type);
// Get the type of the variable on the top of the stack
JsjValueType jsjcGetTopType();
// If the top of the stack was read from an int variable, return its index, or -1
int jsjcGetTopIntVar();
// Pop off the stack to a register
JsjValueType jsjcPop(int reg);
// Add a value to the stack pointer (only multiple of 4)
void jsjcAddSP(int amt);
// Subtract a value from the stack pointer (only multiple of 4)
void jsjcSubSP(int amt);
// reg = mem[regAddr + offset]
void jsjcLoadImm(int reg, int regAddr, int offset);
// mem[regAddr + offset] = reg
void jsjcStoreImm(int reg, int regAddr, int offset);

void jsjcPushAll();
void jsjcPopAllAndReturn();

/// Get the number of a register that we're free to use (or error is none free) and mark as in use
int jsjcClaimFreeReg();
/// Mark a register returned by jsjcClaimFreeReg as unused
void jsjcReturnFreeReg(int reg);

#endif /* JSJITC_H_ */
#endif /* ESPR_JIT */
