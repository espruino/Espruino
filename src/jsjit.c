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

#include "jsjit.h"
#include "jsjitc.h"
#include "jsinteractive.h"
#include "jswrapper.h"

#define JSP_ASSERT_MATCH(TOKEN) { assert(0+lex->tk==(TOKEN));jslGetNextToken(); } // Match where if we have the wrong token, it's an internal error
#define JSP_MATCH_WITH_RETURN(TOKEN, RETURN_VAL) if (!jslMatch((TOKEN))) return RETURN_VAL;
#define JSP_MATCH_WITH_CLEANUP(TOKEN, CLEANUP_CODE) { if (!jslMatch((TOKEN))) { CLEANUP_CODE; return; } }
#define JSP_MATCH(TOKEN) if (!jslMatch((TOKEN))) return; // Match where the user could have given us the wrong token
#define JSJ_PARSING (!(execInfo.execute&EXEC_EXCEPTION))

// ----------------------------------------------------------------------------
void jsjUnaryExpression();
void jsjAssignmentExpression();
void jsjExpression();
void jsjStatement();
void jsjBlockOrStatement();
// ----------------------------------------------------------------------------
// These are helper functions that get called FROM the JITed code

/// Look up 'parent.a[index]'. Utility function called from JIT code
uint64_t _jsjxObjectLookup(JsVar *index, JsVar *parent, JsVar *a) {
  JsVar *resultParent = jsvSkipNameWithParent(a,true,parent);
  jsvUnLock2(a, parent);
  JsVar *resultA = 0;
  if (resultParent)
    resultA = jspGetVarNamedField(resultParent, index, true);
  if (!resultA) {
    if (jsvHasChildren(resultParent)) {
      // if no child found, create a pointer to where it could be
      // as we don't want to allocate it until it's written
      resultA = jsvCreateNewChild(resultParent, index, 0);
    } else {
      jsExceptionHere(JSET_ERROR, "Field or method %q does not already exist, and can't create it on %t", index, resultParent);
    }
  }
  jsvUnLock(index);
  return ((uint64_t)(size_t)resultA) | (((uint64_t)(size_t)resultParent)<<32);
}

// Like jspeFunctionCall but we unlock ALL the vars supplied
NO_INLINE JsVar *_jsjxFunctionCallAndUnLock(JsVar *functionName, JsVar *thisArg, bool isParsing, int argCount, JsVar **argPtr) {
  JsVar *function = jsvSkipName(functionName);
  JsVar *r = jspeFunctionCall(function, functionName, thisArg, isParsing, argCount, argPtr);
  jsvUnLockMany(argCount, argPtr);
  jsvUnLock3(function, functionName, thisArg);
  return r;
}

// Call jsvReplaceWithOrAddToRoot but unlock (and skip names on) the second argument
NO_INLINE JsVar *_jsxAssignment(JsVar *dst, JsVar *src) {
  src = jsvSkipNameAndUnLock(src);
  jsvReplaceWithOrAddToRoot(dst, src);
  jsvUnLock(src);
  return dst;
}

// Handle postfix inc and dec nicely - without us having to add a bunch of extra code. var is unlocked automatically, the result is returned
NO_INLINE JsVar *_jsxPostfixIncDec(JsVar *var, char op) {
  JsVar *one = jsvNewFromInteger(1);
  JsVar *oldValue = jsvAsNumberAndUnLock(jsvSkipName(var)); // keep the old value (but convert to number)
  JsVar *res = jsvMathsOpSkipNames(var, one, op);
  jsvReplaceWith(var, res);
  jsvUnLock3(var,res,one);
  return oldValue; // return the number from before we incremented
}

// Handle prefix inc and dec nicely - without us having to add a bunch of extra code
NO_INLINE JsVar *_jsxPrefixIncDec(JsVar *var, char op) {
  JsVar *one = jsvNewFromInteger(1);
  JsVar *res = jsvMathsOpSkipNames(var, one, op);
  jsvReplaceWith(var, res);
  jsvUnLock2(res, one);
  return var; // return the number from before we incremented
}

// Handle +=/-=/etc nicely - without us having to add a bunch of extra code (unlocks rhs)
NO_INLINE JsVar *_jsxMathAssignment(JsVar *var, JsVar *rhs, char op) {
  JsVar *res = jsvMathsOpSkipNames(var, rhs, op);
  jsvReplaceWith(var, res);
  jsvUnLock2(res, rhs);
  return var; // return the number from before we incremented
}

NO_INLINE JsVar *_jsxMathsOpSkipNamesAndUnLock(JsVar *a, JsVar *b, int op) {
  JsVar *r = jsvMathsOpSkipNames(a,b,op);
  jsvUnLock2(a,b);
  return r;
}

// Maths on two ints, for the ops __jsjBinaryExpression says are an 'isIntOp'. Integer overflow is ignored (see README_JIT.md)
NO_INLINE JsVarInt _jsxIntOp(JsVarInt a, JsVarInt b, int op) {
  if (op=='+') return (JsVarInt)((JsVarIntUnsigned)a + (JsVarIntUnsigned)b);
  if (op=='-') return (JsVarInt)((JsVarIntUnsigned)a - (JsVarIntUnsigned)b);
  if (op=='&') return a&b;
  if (op=='|') return a|b;
  if (op=='^') return a^b;
  if (op==LEX_LSHIFT) return (JsVarInt)((JsVarIntUnsigned)a << (b&31));
  if (op==LEX_RSHIFT) return a >> (b&31);
  // Comparisons: work out <, > or ==, then invert for >=, <= and !=
  bool r;
  if (op=='<' || op==LEX_GEQUAL) r = a<b;
  else if (op=='>' || op==LEX_LEQUAL) r = a>b;
  else r = a==b; // LEX_EQUAL, LEX_TYPEEQUAL, LEX_NEQUAL, LEX_NTYPEEQUAL
  if (op==LEX_GEQUAL || op==LEX_LEQUAL || op==LEX_NEQUAL || op==LEX_NTYPEEQUAL) r = !r;
  return r;
}

// Compare a JsVar (which is unlocked) with an int, returning a bool
NO_INLINE bool _jsxCompareIntAndUnLock(JsVar *a, JsVarInt b, int op) {
  a = jsvSkipNameAndUnLock(a);
  if (jsvIsInt(a)) {
    JsVarInt ai = a->varData.integer;
    jsvUnLock(a);
    return _jsxIntOp(ai, b, op) != 0;
  }
  return jsvGetBoolAndUnLock(_jsxMathsOpSkipNamesAndUnLock(a, jsvNewFromInteger(b), op));
}

// Add a variable to the current scope (eg VAR statement), and return it
NO_INLINE JsVar *_jsxAddVar(const char *name) {
  JsVar *scope = jspeiGetTopScope();
  JsVar *a = jsvFindOrAddChildFromString(scope, name);
  jsvUnLock(scope);
  return a;
}

// Assign to a variable for its initial assignment (VAR/LET/CONST) and unlock it
NO_INLINE void _jsxVarInitialAssign(JsVar *a, bool isConstant, JsVar *initialValue) {
  if (!a) return; // no memory
  if (initialValue) {
    initialValue = jsvSkipNameAndUnLock(initialValue);
    jsvReplaceWith(a, initialValue);
  }
  if (isConstant)
    a->flags |= JSV_CONSTANT;
  jsvUnLock2(a, initialValue);
}

// When parsing {a:5} this is called to add each new object element. It unlocks 'varName' and 'value'
NO_INLINE void _jsxObjectNewElement(JsVar *object, JsVar *varName, JsVar *value) {
  JsVar *contentsName = jsvFindChildFromVar(object, varName, true);
  if (contentsName)
    jsvUnLock(jsvSetValueOfName(contentsName, value));
  jsvUnLock2(varName, value);
}

// When parsing [1,2,3] this is called to add each new array item. It unlocks 'value'
NO_INLINE void _jsxArrayNewElement(JsVar *array, uint32_t index, JsVar *value) {
  JsVar *indexName = jsvMakeIntoVariableName(jsvNewFromInteger(index),  value);
  if (indexName) { // could be out of memory
    jsvAddName(array, indexName);
    jsvUnLock(indexName);
  }
  jsvUnLock(value);
}

// Return a locked 'this' variable
NO_INLINE JsVar *_jsxGetThis() {
  return jsvLockAgain( execInfo.thisVar ? execInfo.thisVar : execInfo.root );
}

// Called before function is called in `new Foo(...)` - sets up a 'this' to be used in the call
NO_INLINE JsVar *_jsxConstructorStart(JsVar *funcName) {
  JsVar *thisObj = jsvNewObject();
  if (!thisObj) return 0; // out of memory
  // Make sure the function has a 'prototype' var
  JsVar *func = jsvSkipName(funcName);
  JsVar *prototypeName = jspGetNamedField(func, JSPARSE_PROTOTYPE_VAR, true);
  jspEnsureIsPrototype(func, prototypeName); // make sure it's an object
  jsvAddNamedChildAndUnLock(thisObj, jsvSkipNameAndUnLock(prototypeName), JSPARSE_INHERITS_VAR);
  jsvUnLock(func);
  return jsvLockAgain(thisObj); // object gets used twice (this for function, and possible return value)
}

// Called after function is called in `new Foo(...)` - if the function returned a value, use that, otherwise use 'thisObj'
NO_INLINE JsVar *_jsxConstructorEnd(JsVar *returnVal, JsVar *thisObj) {
  if (returnVal) {
    jsvUnLock(thisObj);
    thisObj = returnVal;
  }
  return thisObj;
}
// ----------------------------------------------------------------------------

/// Pop a var off the stack - we assume vars on the stack are locked
void jsjPopAsVar(int reg) {
  JsjValueType varType = jsjcPop(reg);
  jsjcConvertToJsVar(reg, varType);
}

/// Pops a var without a name. If the var on the stack was a name we skip it and unlock it
void jsjPopNoName(int reg) {
  if (jsjcGetTopType()!=JSJVT_JSVAR) {
    // if we know we don't have a name here, we can skip jsvSkipNameAndUnLock
    jsjPopAsVar(reg);
    return;
  }
  jsjPopAsVar(0); // a -> r0
  jsjcCall(jsvSkipNameAndUnLock);
  if (reg != 0) jsjcMov(reg, 0);
}

void jsjPopAsBool(int reg) {
  JsjValueType varType = jsjcGetTopType();
  if (varType == JSJVT_BOOL || varType == JSJVT_INT || varType == JSJVT_UNDEFINED) {
    jsjcPop(reg); // easy - just pass through
  } else { // JsVar - pop off and convert
    jsjPopNoName(0);
    jsjcCall(jsvGetBoolAndUnLock); // optimisation: we should know if we have a var or a name here, so can skip jsvSkipNameAndUnLock sometimes
    if (reg != 0) jsjcMov(reg, 0);
  }
}

void jsjPopAndUnLock() {
  JsjValueType t = jsjcPop(0); // a -> r0
  if (JSJVT_NEEDS_UNLOCK(t)) jsjcCall(jsvUnLock); // we're throwing this away now - unlock if needed
}

// Write the code to create variable 'var' in register 'reg'. Clobbers r0-r3
void jsjJsVar(int reg, JsVar *var) {
  if (jsvIsString(var)) {
    int len = jsjcLiteralString(1, var, false);
    jsjcLiteral32(0, len);
    jsjcCall(jsvNewStringOfLength);
    if (reg) jsjcMov(reg, 0);
  } else if (jsvIsSimpleInt(var)) {
    jsjcLiteral32(0, (uint32_t)jsvGetInteger(var));
    jsjcCall(jsvNewFromInteger);
    if (reg) jsjcMov(reg, 0);
  } else {
    jsjcLiteral32(reg, 0);
    jsExceptionHere(JSET_ERROR, "jsjJsVar for %t not implemented yet", var);
  }
}

/// Code to add at the beginning of the function
void jsjFunctionStart() {
  DEBUG_JIT("; Function start\n");
  jsjcPushAll(); // Function start - push all registers since we're not meant to mess with r4..r7
}

/// Code to add right at the end of the function (or when we return)
void jsjFunctionReturn(bool isReturnStatement) {
  DEBUG_JIT("; Function return\n");
  int oldStackDepth = jit->stackDepth;
  // int vars are at the bottom of the stack (see jsjScanEnd) and we don't want to be trying to unlock them!
  int unlockCount = jit->stackDepth - jit->intVarCount;
  if (unlockCount) {
    jsjcMov(4, 0); // save r0 (return value)
    jsjcMov(1, JSJAR_SP);
    jsjcLiteral32(0, unlockCount);
    for (int i=jit->intVarCount;i<jit->stackDepth;i++)
      assert(jit->typeStack[i]==JSJVT_JSVAR || jit->typeStack[i]==JSJVT_JSVAR_NO_NAME);
    jsjcCall(jsvUnLockMany);
    jsjcMov(0, 4); // restore r0
  }
  if (jit->varCount)
    jsjcAddSP(4*jit->varCount); // pop off anything on the stack
  // actual stack depth is stackDepth but at this point varCount==stackDepth we hope
  // and if not an assert will catch us
  jsjcPopAllAndReturn(); // pop r4...r7
  // If it's a return, put stack depth back where it was
  // so it's correct for the rest of the code
  if (isReturnStatement)
    jit->stackDepth = oldStackDepth;
}

/* jit->vars maps each variable's name to a JsjVarInfo (stored as an int).
 *
 * A variable can be stored on the stack as a raw int (JsjVarInfo.isInt) rather than a JsVar if:
 *  - The first time we see it is a `var/let/const x = ...` declaration
 *  - Every assignment to it (including that one) is an int literal, or is ++/--/+=/-=/etc
 *    with an int literal (see jsjScanAssignAndUnLock)
 *  - It's only used inside the if/loop block it was declared in (so it can never be read before
 *    it's declared - see jsjRegionEnd)
 * Those vars are never created in the function's scope, so nothing else (eg. `eval`) can see them.
 */
typedef union {
  int value; ///< What's actually stored in jit->vars
  struct {
    unsigned int index : 16;   ///< Index of the variable on the stack (0 = bottom). Only valid after jsjScanEnd
    unsigned int noName : 1;   ///< The variable on the stack is a value, not a NAME (eg. a pin), so needs no SkipName
    unsigned int declared : 1; ///< First seen in a var/let/const (so we create it in our scope with _jsxAddVar)
    unsigned int isInt : 1;    ///< The variable can be stored as an int (see above)
    unsigned int depth : 10;   ///< SCAN: jit->regionDepth when it was declared, or VARINFO_DEPTH_CLOSED if that region has ended
  };
} JsjVarInfo;
#define VARINFO_DEPTH_CLOSED 0x3FF ///< JsjVarInfo.depth when the region a var was declared in has ended

/// Is this token '=', '+=', etc?
static bool jsjIsAssignOp(int tk) {
  return tk=='=' || jspConvertAssignmentToOp(tk)!=tk;
}

unsigned int jsjGetBinaryExpressionPrecedence(int op);
/// Is this a maths op that _jsxIntOp can handle?
static bool jsjIsIntOp(int op) {
  // precedence 3..9 covers | ^ & == != < > <= >= << >> + -, apart from these two
  unsigned int precedence = jsjGetBinaryExpressionPrecedence(op);
  return precedence>=3 && precedence<=9 && op!=LEX_R_INSTANCEOF && op!=LEX_RSHIFTUNSIGNED;
}

/// Get the offset from SP of variable number 'varIndex'
static int jsjGetVarOffset(int varIndex) {
  return (jit->stackDepth - (varIndex+1)) * 4;
}

/// Look up a builtin variable (eg. a pin) by name
static JsVar *jsjFindBuiltIn(JsVar *name) {
  char tokenName[JSLEX_MAX_TOKEN_LENGTH];
  jsvGetString(name, tokenName, sizeof(tokenName));
  return jsvSkipNameAndUnLock(jswFindBuiltIn(execInfo.root, execInfo.root, tokenName));
}

/// Get the info for 'varEntry' (a name in jit->vars). All zeros if it has no info yet
static JsjVarInfo jsjGetVarInfo(JsVar *varEntry) {
  JsjVarInfo info;
  info.value = jsvGetIntegerAndUnLock(jsvSkipName(varEntry));
  return info;
}

/// Set the info for 'varEntry' (a name in jit->vars)
static void jsjSetVarInfo(JsVar *varEntry, JsjVarInfo info) {
  JsVar *v = jsvNewFromInteger(info.value);
  jsvSetValueOfName(varEntry, v);
  jsvUnLock(v);
}

/// SCAN: the variable 'varEntry' (a name in jit->vars, which is unlocked) is assigned to. isIntAssign=false if it can't be an int now
static void jsjScanAssignAndUnLock(JsVar *varEntry, bool isIntAssign) {
  if (varEntry && !isIntAssign) {
    JsjVarInfo info = jsjGetVarInfo(varEntry);
    info.isInt = false;
    jsjSetVarInfo(varEntry, info);
  }
  jsvUnLock(varEntry);
}

typedef enum {
  JSJVI_REGION_END, ///< SCAN: a region (if/loop body) has ended - mark int vars that were declared in it as closed
  JSJVI_COUNT_INTS, ///< SCAN end: count up int vars into jit->intVarCount (and clear isInt if we can't have that many)
  JSJVI_CREATE      ///< SCAN end: give each var its index on the stack, and create the code to put it there
} JsjVarsIteration;

/// Iterate over all variables in jit->vars, updating their JsjVarInfo
static void jsjIterateVars(JsjVarsIteration action) {
  /* Int vars go at the bottom of the stack (indices 0..intVarCount-1, space made by jsjScanEnd)
  and JsVars go above them, so we keep a separate count of the next index for each */
  int nextIntIndex = 0, nextVarIndex = jit->intVarCount;
  JsvObjectIterator it;
  jsvObjectIteratorNew(&it, jit->vars);
  while (jsvObjectIteratorHasValue(&it)) {
    JsjVarInfo info = jsjGetVarInfo(it.var);
    if (action==JSJVI_REGION_END) {
      /* The region we're leaving was where this var was declared, so it may not have
      been set. If it's used again, jsjFactorIDAndUnLock will see that and make it a JsVar */
      if (info.isInt && info.depth==jit->regionDepth)
        info.depth = VARINFO_DEPTH_CLOSED;
    } else if (action==JSJVI_COUNT_INTS) {
      /* We can only track the type of JSJ_TYPE_STACK_SIZE things on the stack,
      so we can't have more int vars than that */
      if (info.isInt && jit->intVarCount<JSJ_TYPE_STACK_SIZE)
        jit->intVarCount++;
      else
        info.isInt = false;
    } else { // JSJVI_CREATE
      if (info.isInt) { // int var - jsjScanEnd already made space for it at the bottom of the stack
        info.index = nextIntIndex++;
      } else { // JsVar - create code to find/create the variable and push it onto the stack
        JsVar *name = jsvObjectIteratorGetKey(&it);
        JsVar *builtin = NULL;
        if (info.declared) {
          DEBUG_JIT("; Variable Decl %j\n", name);
          jsjcLiteralString(0, name, true); // null terminated string in r0
          jsjcCall(_jsxAddVar); // _jsxAddVar(r0:name)
        } else {
          builtin = jsjFindBuiltIn(name);
          if (jsvIsPin(builtin)) { // it's a built-in pin - just create it in place rather than searching
            DEBUG_JIT("; Native Pin %j\n", name);
            jsjcLiteral32(0, jsvGetInteger(builtin));
            jsjcCall(jsvNewFromPin);
            info.noName = true; // we're sure there's no name
          } else { // just search for the variable the normal way
            /* We can't create native functions here because of #2690 - eg `NRF.emit` needs to use the 'real' NRF as 'this' */
            DEBUG_JIT("; Find Variable %j\n", name);
            jsjcLiteralString(0, name, true); // null terminated string in r0
            jsjcCall(jspGetNamedVariable); // Find the var in the current scopes (always returns something even if it's jsvNewChild)
          }
        }
        jsvUnLock2(name, builtin);
        jsjcPush(0, info.noName ? JSJVT_JSVAR_NO_NAME : JSJVT_JSVAR);
        info.index = nextVarIndex++;
      }
    }
    jsjSetVarInfo(it.var, info);
    jsvObjectIteratorNext(&it);
  }
  jsvObjectIteratorFree(&it);
  if (action==JSJVI_CREATE) jit->varCount = nextVarIndex;
}

/// Called before code that might not be executed (if/loops)
static void jsjRegionStart() {
  jit->regionDepth++;
}

/// Called after code that might not be executed (if/loops)
static void jsjRegionEnd() {
  if (jit->phase == JSJP_SCAN) jsjIterateVars(JSJVI_REGION_END);
  jit->regionDepth--;
}

/// Called at the end of the SCAN phase - creates the code that puts our variables on the stack
static void jsjScanEnd() {
  jsvUnLock(jit->scanAssignVar);
  jit->scanAssignVar = 0;
  if (!JSJ_PARSING) return;
  jsjIterateVars(JSJVI_COUNT_INTS);
  if (jit->intVarCount) { // int vars go first, and we don't need to initialise them
    jsjcSubSP(4*jit->intVarCount);
    for (int i=0;i<jit->intVarCount;i++)
      jit->typeStack[i] = JSJVT_INT;
  }
  jsjIterateVars(JSJVI_CREATE);
}

/* Called when we encounter an ID. In the SCAN phase this adds it to our 'jit->vars' list,
(creationOp==LEX_R_VAR/LET/CONST if it's being declared, or LEX_ID if it's just used).
In the EMIT phase it pushes the variable onto the stack.
If the ID was something built-in, its value is returned (we pass this into FactorMember) */
JsVar *jsjFactorIDAndUnLock(JsVar *name, LEX_TYPES creationOp) {
  // search for var in our list...
  JsVar *varEntry = jsvFindChildFromVar(jit->vars, name, true/*addIfNotFound*/);
  JsVar *varEntryVal = jsvSkipName(varEntry);
  bool isNew = !varEntryVal; // no info stored yet
  JsjVarInfo info;
  info.value = jsvGetIntegerAndUnLock(varEntryVal);
  JsVar *builtin = (creationOp==LEX_ID) ? jsjFindBuiltIn(name) : NULL;
  if (jit->phase == JSJP_SCAN) {
    if (isNew) { // We don't have it yet - create a var list entry (see jsjScanEnd)
      if (creationOp!=LEX_ID) { // it's a declaration
        info.declared = true;
        if (lex->tk=='=' && jit->regionDepth<VARINFO_DEPTH_CLOSED) { // could be an int - see jsjScanAssignAndUnLock
          info.isInt = true;
          info.depth = jit->regionDepth;
        }
      }
    } else if (info.depth > jit->regionDepth) // used outside the region where it was declared (or that region has ended)
      info.isInt = false;
    jsjSetVarInfo(varEntry, info);
    if (jsjIsAssignOp(lex->tk)) { // we're about to be assigned to - jsjAssignmentExpression or jsjStatementVar will check what with
      jsvUnLock(jit->scanAssignVar);
      jit->scanAssignVar = jsvLockAgain(varEntry);
    }
  } else if (jit->phase == JSJP_EMIT) { // Now, we have the var already - just reference it
    DEBUG_JIT("; Reference var %j\n", name);
    jsjcLoadImm(0, JSJAR_SP, jsjGetVarOffset(info.index));
    if (info.isInt) { // An int - we can just use it directly
      jsjcPush(0, (jit->stackDepth < JSJ_TYPE_STACK_SIZE) ? (JsjValueType)(JSJVT_INT_VAR + info.index) : JSJVT_INT);
    } else {
      jsjcCall(jsvLockAgain);
      jsjcPush(0, info.noName ? JSJVT_JSVAR_NO_NAME : JSJVT_JSVAR);
    }
  }
  jsvUnLock2(varEntry, name);
  return builtin;
}

/// EMIT: Is 'name' an int var? If so return its index, otherwise -1
static int jsjGetIntVarIndex(JsVar *name) {
  JsVar *varEntry = jsvFindChildFromVar(jit->vars, name, false);
  JsjVarInfo info = jsjGetVarInfo(varEntry);
  jsvUnLock(varEntry);
  return info.isInt ? (int)info.index : -1;
}

/// EMIT: Store r0 into int var 'varIndex'
static void jsjStoreIntVar(int varIndex) {
  jsjcStoreImm(0, JSJAR_SP, jsjGetVarOffset(varIndex));
}

/// EMIT: r0 = r0 +/- 1 (op = LEX_PLUSPLUS/LEX_MINUSMINUS) then store in int var 'varIndex'
static void jsjIntVarIncDec(int varIndex, int op) {
  jsjcLiteral8(1, 1);
  jsjcLiteral8(2, op==LEX_PLUSPLUS ? '+' : '-');
  jsjcCall(_jsxIntOp);
  jsjStoreIntVar(varIndex);
}

/// EMIT: an int var was assigned something that isn't an int - jsjScanAssignAndUnLock should have stopped this
static void jsjIntVarError() {
  jsExceptionHere(JSET_ERROR, "JIT: can't assign to int var");
}

/// EMIT: we're about to assign to the top of the stack, but it's not an int var. If it's an int it's probably
/// a copy of an int var we can't assign to (eg `(i)=1` or `i` when the type stack is full) - so error
static void jsjIntVarCheck() {
  if (jsjcGetTopType()==JSJVT_INT) jsjIntVarError();
}

void jsjFactorObject() {
  int regObject;
  if (jit->phase == JSJP_EMIT) {
    DEBUG_JIT("; New Object\n");
    // create the object
    jsjcCall(jsvNewObject);
    regObject = jsjcClaimFreeReg();
    jsjcMov(regObject, 0); // Store it in regObject
  }
  /* JSON-style object definition */
  JSP_ASSERT_MATCH('{');
  while (JSJ_PARSING && lex->tk != '}') {
    JsVar *varName = 0;
    // we only allow strings or IDs on the left hand side of an initialisation
    if (jslIsIDOrReservedWord()) {
      varName = jslGetTokenValueAsVar();
      jslGetNextToken(); // skip over current token
    } else if (
        lex->tk==LEX_STR ||
        lex->tk==LEX_FLOAT ||
        lex->tk==LEX_INT) {
      JsVar *jspeFactor(); // use the main parser to get these into a var for us!
      varName = jspeFactor();
    } else {
      JSP_ASSERT_MATCH(LEX_ID); // fail nicely
    }
    JSP_MATCH_WITH_CLEANUP(':', jsvUnLock(varName));
    jsjAssignmentExpression();
    if (jit->phase == JSJP_EMIT) {
      int regValue = jsjcClaimFreeReg();
      varName = jsvAsArrayIndexAndUnLock(varName);
      DEBUG_JIT("; New Object field %j\n", varName);
      jsjPopNoName(regValue); // regValue = array item
      jsjJsVar(1, varName); // r1 = index
      jsjcMov(2, regValue); // r2 = array item (copy from regValue)
      jsjcReturnFreeReg(regValue);
      jsjcMov(0, regObject); // r0 = array
      jsjcCall(_jsxObjectNewElement); // unlocks r1 and r2
    }
    jsvUnLock(varName);
    // no need to clean here, as it will definitely be used
    if (lex->tk != '}') JSP_MATCH(',');
  }
  JSP_ASSERT_MATCH('}');
  if (jit->phase == JSJP_EMIT) {
    // push the finished object on the stack
    jsjcPush(regObject, JSJVT_JSVAR_NO_NAME);
    jsjcReturnFreeReg(regObject);
  }
}

void jsjFactorArray() {
  uint32_t idx = 0; // current array index
  int regArray;
  if (jit->phase == JSJP_EMIT) {
    // create the array
    jsjcCall(jsvNewEmptyArray);
    regArray = jsjcClaimFreeReg();
    jsjcMov(regArray, 0); // Store it in regArray
  }

  /* JSON-style array */
  JSP_ASSERT_MATCH('[');
  while (JSJ_PARSING && lex->tk != ']') {
    if (lex->tk != ',') { // #287 - [,] and [1,2,,4] are allowed
      jsjAssignmentExpression();
      if (jit->phase == JSJP_EMIT) {
        jsjPopNoName(2); // r2 = array item
        jsjcLiteral32(1, idx); // r1 = index
        jsjcMov(0, regArray); // r0 = array
        jsjcCall(_jsxArrayNewElement); // unlocks r2
      }
    }
    if (lex->tk != ']') JSP_MATCH(',');
    idx++;
  }
  JSP_MATCH(']');
  if (jit->phase == JSJP_EMIT) {
    jsjcMov(0, regArray); // r0 = array
    jsjcLiteral32(1, idx); // r1 = array size
    jsjcLiteral32(2, 0); // r1 = truncate = false
    jsjcCall(jsvSetArrayLength);
    // push the finished array on
    jsjcPush(regArray, JSJVT_JSVAR_NO_NAME);
    jsjcReturnFreeReg(regArray);
  }
}

/* If the Factor was something built-in, its value is returned (we pass this into FactorMember) */
JsVar *jsjFactor() {
  if (!jspCheckStackPosition()) return 0;
  JsVar *builtin = NULL;
  if (lex->tk==LEX_ID) {
    JsVar *name = jslGetTokenValueAsVar();
    JSP_ASSERT_MATCH(LEX_ID);
    builtin = jsjFactorIDAndUnLock(name, LEX_ID);
  } else if (lex->tk==LEX_INT) {
    int64_t v = jsvGetLongIntegerAndUnLock(jslGetTokenValueAsVar());
    JSP_ASSERT_MATCH(LEX_INT);
    if (jit->phase == JSJP_EMIT) {
      if (v>>32) {
        jsjcLiteral64(0, (uint64_t)v);
        jsjcCall(jsvNewFromLongInteger);
        jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME, FIXME - push an int and convert later
      } else {
        jsjcLiteral32(0, (uint32_t)v);
        jsjcPush(0, JSJVT_INT);
      }
    }
  } else if (lex->tk==LEX_FLOAT) {
    double v = stringToFloat(jslGetTokenValueAsString());
    JSP_ASSERT_MATCH(LEX_FLOAT);
    if (jit->phase == JSJP_EMIT) {
      jsjcLiteral64(0, *((uint64_t*)&v));
      jsjcCall(jsvNewFromFloat);
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
    }
  } else if (lex->tk=='(') {
    JSP_ASSERT_MATCH('(');
    // Just parse a normal expression (which can include commas)
    jsjExpression();
    // FIXME: Arrow functions??
    JSP_MATCH_WITH_RETURN(')', 0);
  } else if (lex->tk==LEX_R_TRUE || lex->tk==LEX_R_FALSE) {
    if (jit->phase == JSJP_EMIT) {
      jsjcLiteral32(0, lex->tk==LEX_R_TRUE);
      jsjcPush(0, JSJVT_BOOL);
    }
    JSP_ASSERT_MATCH(lex->tk);
  } else if (lex->tk==LEX_R_NULL) {
    JSP_ASSERT_MATCH(LEX_R_NULL);
    if (jit->phase == JSJP_EMIT) {
      jsjcLiteral32(0, JSV_NULL);
      jsjcCall(jsvNewWithFlags);
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
    }
  } else if (lex->tk==LEX_R_UNDEFINED) {
    JSP_ASSERT_MATCH(LEX_R_UNDEFINED);
    if (jit->phase == JSJP_EMIT) {
      jsjcLiteral32(0, 0);
      jsjcPush(0, JSJVT_UNDEFINED);
    }
  } else if (lex->tk==LEX_STR) {
    JsVar *a = jslGetTokenValueAsVar();
    JSP_ASSERT_MATCH(LEX_STR);
    if (jit->phase == JSJP_EMIT) {
      jsjJsVar(0, a);
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
    }
    jsvUnLock(a);
  } else if (lex->tk=='{') {
    jsjFactorObject();
  } else if (lex->tk=='[') {
    jsjFactorArray();
  /*} else if (lex->tk==LEX_R_FUNCTION) {
    JSP_ASSERT_MATCH(LEX_R_FUNCTION);
    return jsjFunctionDefinition(true);*/
  } else if (lex->tk==LEX_R_THIS) {
    JSP_ASSERT_MATCH(LEX_R_THIS);
    if (jit->phase == JSJP_EMIT) {
      jsjcCall(_jsxGetThis);
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
    }
  /*} else if (lex->tk==LEX_R_DELETE) {
    return jsjFactorDelete();
  } else if (lex->tk==LEX_R_TYPEOF) {
    return jsjFactorTypeOf();
  */} else if (lex->tk==LEX_R_VOID) {
    JSP_ASSERT_MATCH(LEX_R_VOID);
    if (jit->phase == JSJP_EMIT) {
      jsjUnaryExpression();
      jsjcCall(jsvUnLock);
      jsjcLiteral32(0, 0);
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
    }
  } else JSP_MATCH_WITH_RETURN(LEX_EOF, 0);
  return builtin;
}

// Just parses/executes arguments and throws them away
void jsjFactorFunctionIgnoreRemainingArguments() {
  if (lex->tk!=')') {
    DEBUG_JIT_EMIT("; FUNCTION CALL ignore arguments\n");
    while (JSJ_PARSING && lex->tk!=')' && lex->tk!=LEX_EOF) {
      jsjAssignmentExpression();
      if (jit->phase == JSJP_EMIT) jsjPopAndUnLock();
      if (lex->tk!=')') JSP_MATCH(',');
    }
  }
  JSP_MATCH(')');
}

bool jsjIsSupportedArgType(JsnArgumentType t) {
  return
    (t==JSWAT_VOID) ||
    (t==JSWAT_INT32) ||
    (t==JSWAT_BOOL) ||
    (t==JSWAT_JSVAR) ||
    (t==JSWAT_JSVARFLOAT);
}

/* Parse ./[] - return true if the parent of the current item is currently on the stack
builtin is set if the Factor was something built-in (eg `E`/`Math`/etc)
*/
bool jsjFactorMember(JsVar *builtin) {
  bool parentOnStack = false;
  while ((lex->tk=='.' || lex->tk=='[') && JSJ_PARSING) {
    bool doLookup = true;
    if (lex->tk == '.') { // ------------------------------------- Record Access
      JSP_ASSERT_MATCH('.');
      if (jslIsIDOrReservedWord()) {
        if (jit->phase == JSJP_EMIT) {
          if (builtin) { // FIXME: what about simple functions like 'getTime'? perhaps we need this check in a function we call in other places?
            JsVar *fn = jswFindBuiltIn(builtin, builtin, jslGetTokenValueAsString());
            DEBUG_JIT("; Native member function .%s\n", jslGetTokenValueAsString());
            if (jsvIsNativeFunction(fn)) {
              jslGetNextToken(); // skip over current token (we checked above that it was an ID or reserved word)
              // TODO: in these cases with simple arguments, we could skip _jsjxFunctionCallAndUnLock and could parse
              // arguments onto the stack ourselves, which would be way faster
              doLookup = false;
              bool isFunctionCall = lex->tk=='(';
              //if (isFunctionCall) DEBUG_JIT("; Native fn args 0x%04x\n", fn->varData.native.argTypes);
              //if (isFunctionCall && fn->varData.native.argTypes==(JSWAT_VOID | (JSWAT_JSVAR << (JSWAT_BITS*1))) { // void fn(JsVar)
              uint16_t argType = fn->varData.native.argTypes;
              JsnArgumentType returnType = argType&JSWAT_MASK;
              JsnArgumentType arg1Type = (argType>>JSWAT_BITS)&JSWAT_MASK;
              bool noOtherArgs = (argType&~(JSWAT_MASK | (JSWAT_MASK<<JSWAT_BITS) | JSWAT_THIS_ARG)) == 0;
              bool hasThis = argType & JSWAT_THIS_ARG;
              // int/float args are only handled for functions without 'this' (eg. Math.cos) - a double with 'this' would need r2:r3
              bool argNeedsConvert = arg1Type==JSWAT_INT32 || arg1Type==JSWAT_JSVARFLOAT;
              if (isFunctionCall && jsjIsSupportedArgType(returnType) && jsjIsSupportedArgType(arg1Type) && noOtherArgs &&
                  !(hasThis && argNeedsConvert)) {
                // handle supported args+return type only
                bool argNeedsUnlock = false; // JsVar argument in regArg, unlocked after the call
                int regArg = 0;
                JSP_ASSERT_MATCH('(');
                if (arg1Type) {
                  DEBUG_JIT_EMIT("; FUNCTION CALL NATIVE WITH ARGUMENT\n");
                  if (lex->tk!=')') {
                    jsjAssignmentExpression();
                  } else { // no argument, but we still need something
                    jsjcLiteral8(0,0);
                    jsjcPush(0, JSJVT_UNDEFINED);
                  }
                } else DEBUG_JIT_EMIT("; FUNCTION CALL NATIVE\n");
                jsjFactorFunctionIgnoreRemainingArguments();
                if (hasThis) { // void this.fn(arg)
                  if (arg1Type) {
                    if (arg1Type == JSWAT_JSVAR) jsjPopNoName(1);
                    else jsjPopAsBool(1); // JSWAT_BOOL
                  }
                  jsjPopNoName(0); // parent
                } else { // void fn(arg)
                  /* The parent (eg. 'Math') is on the stack below the argument. Pop the argument into
                  a free register first, so that unlocking the parent doesn't clobber it */
                  bool argIsInt = false;
                  argNeedsUnlock = arg1Type == JSWAT_JSVAR; // native functions don't unlock their arguments
                  if (arg1Type) {
                    regArg = jsjcClaimFreeReg();
                    JsjValueType t = jsjcGetTopType();
                    if (arg1Type == JSWAT_BOOL) jsjPopAsBool(regArg);
                    else if (arg1Type == JSWAT_INT32 && (t==JSJVT_INT || t==JSJVT_BOOL)) {
                      jsjcPop(regArg); // already an int - just pass it through
                      argIsInt = true;
                    } else jsjPopNoName(regArg); // JsVar (int/float args are converted below)
                  }
                  jsjPopAndUnLock(); // parent
                  if (arg1Type) {
                    jsjcMov(0, regArg);
                    if (!argNeedsUnlock) jsjcReturnFreeReg(regArg);
                    if (arg1Type == JSWAT_INT32 && !argIsInt) jsjcCall(jsvGetIntegerAndUnLock);
                    else if (arg1Type == JSWAT_JSVARFLOAT) jsjcCall(jsvGetFloatAndUnLock); // double in r0:r1
                  }
                }
                jsjcCall(fn->varData.native.ptr);
                JsnArgumentType returnType = fn->varData.native.argTypes&JSWAT_MASK;
                JsjValueType pushType;
                if (returnType == JSWAT_VOID) {
                  pushType = JSJVT_UNDEFINED;
                } else if (returnType == JSWAT_INT32 || returnType == JSWAT_BOOL) {
                  pushType = JSJVT_INT;
                } else if (returnType == JSWAT_JSVARFLOAT) {
                  jsjcCall(jsvNewFromFloat);
                  pushType = JSJVT_JSVAR_NO_NAME;
                } else {
                  assert(returnType==JSWAT_JSVAR);
                  pushType = JSJVT_JSVAR_NO_NAME;
                }
                if (argNeedsUnlock) { // unlock the JsVar argument, keeping the return value
                  int regRet = jsjcClaimFreeReg();
                  jsjcMov(regRet, 0);
                  jsjcMov(0, regArg);
                  jsjcCall(jsvUnLock);
                  jsjcMov(0, regRet);
                  jsjcReturnFreeReg(regRet);
                  jsjcReturnFreeReg(regArg);
                }
                if (returnType == JSWAT_VOID)
                  jsjcLiteral32(0, 0); // ensure we push 'undefined' for void
                jsjcPush(0, pushType);
              } else {
                int regTmp = jsjcClaimFreeReg();
                jsjPopNoName(regTmp); // parent
                jsjcLiteral32(0, (uint32_t)fn->varData.native.ptr);
                jsjcLiteral32(1, (uint16_t)fn->varData.native.argTypes);
                jsjcCall(jsvNewNativeFunction); // JsVar *jsvNewNativeFunction(void (*ptr)(void), unsigned short argTypes)
                jsjcPush(0, JSJVT_JSVAR); // the function itself
                jsjcPush(regTmp, JSJVT_JSVAR); // parent
                jsjcReturnFreeReg(regTmp);
                parentOnStack = true;
              }
            }
            jsvUnLock(fn);
          }
          if (doLookup) {
            JsVar *a = jslGetTokenValueAsVar();
            jsjcLiteralString(0, a, true); // null terminated
            jsvUnLock(a);
            jslGetNextToken(); // skip over current token (we checked above that it was an ID or reserved word)
            // r0 = string pointer
            jsjcCall(jsvNewFromString);
            // r0 = index (as JsVar)
          }
        } else
          jslGetNextToken(); // skip over current token (we checked above that it was an ID or reserved word)
      } else {
        // incorrect token - force a match fail by asking for an ID
        JSP_MATCH_WITH_RETURN(LEX_ID, false); // if we fail we're stopping compilation anyway
      }
    } else if (lex->tk == '[') { // ------------------------------------- Array Access
      JSP_ASSERT_MATCH('[');
      jsjAssignmentExpression();
      if (jit->phase == JSJP_EMIT) {
        jsjPopNoName(0);
        jsjcCall(jsvAsArrayIndexAndUnLock);
      }
      JSP_MATCH_WITH_RETURN(']', false); // if we fail we're stopping compilation anyway
      // r0 = index
    } else {
      assert(0);
    }
    if (doLookup && jit->phase == JSJP_EMIT) {
      // r0 currently = index
      if (parentOnStack) jsjPopAsVar(1); // r1 = parent
      else jsjcLiteral32(1, 0);
      jsjPopAsVar(2); // r2 = the variable itself
      jsjcCall(_jsjxObjectLookup); // (a,parent) = _jsjxObjectLookup(index, parent, a)
      jsjcPush(0, JSJVT_JSVAR); // a
      jsjcPush(1, JSJVT_JSVAR); // parent
      parentOnStack = true;
    }
  }
  return parentOnStack;
}

void jsjFactorFunctionCall() {
  bool isConstructor = false;
  int regObject; // for constructors, this reg contains the object
  if (lex->tk==LEX_R_NEW) {
    JSP_ASSERT_MATCH(LEX_R_NEW);
    isConstructor = true;
  }
  JsVar *builtin = jsjFactor();
  bool parentOnStack = jsjFactorMember(builtin);
  jsvUnLock(builtin);
  // FIXME: what about 'new'?

  while ((lex->tk=='(' || isConstructor) && JSJ_PARSING) {
    /* Right now, the parent (if parentOnStack) is on the stack,
     followed by the function...

     <top of stack> [funcParent], funcName, <rest of stack>

     NOW PARSE OUR ARGUMENTS

     * Push each new argument onto the stack (it grows down)
     * Args are in the wrong order, so we emit code to swap around the args in the array
     * At the end, SP = what we need as 'argPtr' for jspeFunctionCall

     optimisation: If we knew how many args we had ahead of time, we could subtract that
     from the stack pointer, save it, and then instead of pushing onto the stack we could
     just write direct to the correct address.
     */
    if (isConstructor) {
      if (jit->phase == JSJP_EMIT) {
        DEBUG_JIT_EMIT("; CONSTRUCTOR\n");
        if (parentOnStack) jsjPopAndUnLock(); // ignore any previous parent
        int regFnName = jsjcClaimFreeReg();
        jsjPopAsVar(regFnName); // function name now in regFnName
        // create a new 'this' - which is an object with prototype of the Function
        jsjcMov(0, regFnName);
        jsjcCall(_jsxConstructorStart); // _jsxConstructorStart(funcName) => funcParent
        regObject = jsjcClaimFreeReg();
        jsjcMov(regObject, 0); // regObject = funcParent
        jsjcPush(regFnName, JSJVT_JSVAR); // funcName
        jsjcPush(0, JSJVT_JSVAR); // push funcParent
        jsjcReturnFreeReg(regFnName);
        //  <top of stack> funcParent, funcName, <rest of stack>
      }
      parentOnStack = true;
    }

    int argCount = 0;
    JSP_MATCH('(');
    DEBUG_JIT_EMIT("; FUNCTION CALL arguments\n");
    while (JSJ_PARSING && lex->tk!=')' && lex->tk!=LEX_EOF) {
      argCount++;
      jsjAssignmentExpression();
      if (jit->phase == JSJP_EMIT) {
        // Ensure params are always just JsVar (no int/etc or even names)
        if (jsjcGetTopType() != JSJVT_JSVAR_NO_NAME) {
          jsjPopNoName(0);
          jsjcPush(0, JSJVT_JSVAR_NO_NAME); // push argument to stack
        }
      }
      if (lex->tk!=')') JSP_MATCH(',');
    }
    JSP_MATCH(')');
    if (jit->phase == JSJP_EMIT) {
      // Stack looks like this now:
      //  <top of stack> argN, ... arg2, arg1, [funcParent], funcName, <rest of stack>
      DEBUG_JIT("; FUNCTION CALL argPtr\n");
      jsjcMov(7, JSJAR_SP); // r7 = argPtr
      jsjcPush(7, JSJVT_INT); // argPtr (5th arg - on stack)
      // Args are in the wrong order - we have to swap them around if we have >1!
      if (argCount>1) {
        DEBUG_JIT("; FUNCTION CALL reverse arguments\n");
        for (int i=0;i<argCount/2;i++) {
          int a1 = i*4;
          int a2 = (argCount-(i+1))*4;
          jsjcLoadImm(0, 7, a1); // r0 = memory[argPtr+a1]
          jsjcLoadImm(1, 7, a2); // ...
          jsjcStoreImm(0, 7, a2);
          jsjcStoreImm(1, 7, a1);
        }
      }
      // Stack looks like this now:
      //  <top of stack> arg1, arg2, ... argN, [funcParent], funcName, <rest of stack>
      DEBUG_JIT("; FUNCTION CALL jspeFunctionCall\n");
      // Get function var and parent (r7 == SP)
      if (parentOnStack) { // parent
        jsjcLoadImm(0, 7, 4*(argCount+1)); // r0 = funcName
        jsjcLoadImm(1, 7, 4*(argCount));
      } else { // no parent
        jsjcLoadImm(0, 7, 4*argCount); // r0 = funcName
        jsjcLiteral32(1, 0);
      }
      jsjcLiteral32(2, 0); // isParsing = false
      jsjcLiteral32(3, argCount); // argCount 4th arg
      jsjcCall(_jsjxFunctionCallAndUnLock); // a = _jsjxFunctionCallAndUnLock(funcName, thisArg/parent, isParsing, argCount, argPtr[on stack]);
      DEBUG_JIT("; FUNCTION CALL cleanup stack\n");
      jsjcAddSP(4*(2+argCount+(parentOnStack?1:0))); // pop off argPtr + all the arguments + funcName + parent
      parentOnStack = false;
      if (isConstructor) {
        jsjcMov(1, regObject); // r1 = thisObj
        jsjcReturnFreeReg(regObject);
        jsjcCall(_jsxConstructorEnd); // _jsxConstructorEnd(returnVal, thisObj) => returnVal
      }
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // push return value from jspeFunctionCall
      DEBUG_JIT("; FUNCTION CALL end\n");
      // 'parent', 'funcName' and all args are unlocked by _jsjxFunctionCallAndUnLock
    }
    // Check for another '.'/etc after this function
    isConstructor = false;
    parentOnStack = jsjFactorMember(NULL);
  }
  if ((jit->phase == JSJP_EMIT) && parentOnStack) {
    jsjPopAsVar(0); // remove parent from the stack and unlock it
    jsjcCall(jsvUnLock);
  }
}

/// EMIT: ++/-- (op = LEX_PLUSPLUS/LEX_MINUSMINUS) on the top of the stack, leaving the old (isPostfix) or new value on the stack
static void jsjIncDec(int op, bool isPostfix) {
  int intVar = jsjcGetTopIntVar();
  if (intVar>=0) {
    jsjcPop(0); // old value -> r0
    if (isPostfix) jsjcPush(0, JSJVT_INT); // push result (value BEFORE we inc/dec)
    jsjIntVarIncDec(intVar, op);
    if (!isPostfix) jsjcPush(0, JSJVT_INT); // push result (value AFTER we inc/dec)
  } else {
    jsjIntVarCheck();
    jsjPopAsVar(0); // var -> r0
    jsjcLiteral32(1, op==LEX_PLUSPLUS ? '+' : '-'); // add the operation
    if (isPostfix) {
      jsjcCall(_jsxPostfixIncDec); // JsVar *_jsxPostfixIncDec(JsVar *var, char op)
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // push result (value BEFORE we inc/dec)
    } else {
      jsjcCall(_jsxPrefixIncDec); // JsVar *_jsxPrefixIncDec(JsVar *var, char op)
      jsjcPush(0, JSJVT_JSVAR); // push result (value AFTER we inc/dec) - this is STILL a NAME
    }
  }
}

void __jsjPostfixExpression() {
  while (lex->tk==LEX_PLUSPLUS || lex->tk==LEX_MINUSMINUS) {
    int op = lex->tk; // POSFIX expression =>  i++, i--
    JSP_ASSERT_MATCH(op);
    if (jit->phase == JSJP_EMIT) jsjIncDec(op, true);
  }
}

void jsjPostfixExpression() {
  if (lex->tk==LEX_PLUSPLUS || lex->tk==LEX_MINUSMINUS) {
    // PREFIX expression =>  ++i, --i
    int op = lex->tk;
    JSP_ASSERT_MATCH(op);
    jsjPostfixExpression(); // recurse to get our var...
    if (jit->phase == JSJP_EMIT) jsjIncDec(op, false);
  } else
    jsjFactorFunctionCall();
  __jsjPostfixExpression();
}

void jsjUnaryExpression() {
  if (lex->tk=='!' || lex->tk=='~' || lex->tk=='-' || lex->tk=='+') {
    int op = lex->tk;
    JSP_ASSERT_MATCH(op);
    jsjUnaryExpression();
    if (jit->phase == JSJP_EMIT) {
      jsjPopNoName(0); // value -> r0 (but ensure it's not a name)
      if (op=='!') { // logical not
        jsjcCall(jsvGetBoolAndUnLock);
        jsjcMVN(0,0); // ~
        jsjcLiteral32(1, 1);
        jsjcAND(0,1); // &1   -> convert it back to a boolean
        jsjcPush(0, JSJVT_BOOL);
      } else if (op=='~') { // bitwise not
        jsjcCall(jsvGetIntegerAndUnLock);
        jsjcMVN(0,0); // ~
        jsjcPush(0, JSJVT_INT);
      } else if (op=='-') { // unary minus
        jsjcCall(jsvNegateAndUnLock);
        jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
      } else if (op=='+') { // unary plus (convert to number)
        jsjcCall(jsvAsNumberAndUnLock);
        jsjcPush(0, JSJVT_JSVAR_NO_NAME); // a value, not a NAME
      } else assert(0);
    }
  } else
    jsjPostfixExpression();
}

// Get the precedence of a BinaryExpression - or return 0 if not one
unsigned int jsjGetBinaryExpressionPrecedence(int op) {
  switch (op) {
  case LEX_OROR: return 1; break;
  case LEX_ANDAND: return 2; break;
  case '|' : return 3; break;
  case '^' : return 4; break;
  case '&' : return 5; break;
  case LEX_EQUAL:
  case LEX_NEQUAL:
  case LEX_TYPEEQUAL:
  case LEX_NTYPEEQUAL: return 6;
  case LEX_LEQUAL:
  case LEX_GEQUAL:
  case '<':
  case '>':
  case LEX_R_INSTANCEOF: return 7;
  case LEX_R_IN: return (execInfo.execute&EXEC_FOR_INIT)?0:7;
  case LEX_LSHIFT:
  case LEX_RSHIFT:
  case LEX_RSHIFTUNSIGNED: return 8;
  case '+':
  case '-': return 9;
  case '*':
  case '/':
  case '%': return 10;
  default: return 0;
  }
}

void __jsjBinaryExpression(unsigned int lastPrecedence) {
  /* This one's a bit strange. Basically all the ops have their own precedence, it's not
   * like & and | share the same precedence. We don't want to recurse for each one,
   * so instead we do this.
   *
   * We deal with an expression in recursion ONLY if it's of higher precedence
   * than the current one, otherwise we stick in the while loop.
   */
  unsigned int precedence = jsjGetBinaryExpressionPrecedence(lex->tk);
  while (precedence && precedence>lastPrecedence) {
    int op = lex->tk;
    if (op==LEX_R_IN) {
      JSP_MATCH(LEX_EOF); // not supported yet
      return;
    }
    JSP_ASSERT_MATCH(op);
    // if we have short-circuit ops, then if we know the outcome
    // we don't bother to execute the other op. Even if not
    // we need to tell mathsOp it's an & or |
    if (op==LEX_ANDAND || op==LEX_OROR) { // FIXME function jit() {'jit';return 3||2;} fails

      if (jit->phase == JSJP_EMIT) {
        DEBUG_JIT("; shortcircuit (&&,||)  - first arg just parsed\n");
        DEBUG_JIT("; shortcircuit compare\n"); // TODO: could optimise for bool/int case
        jsjPopNoName(0); // value -> r0 (but ensure it's not a name)
        jsjcPush(0, JSJVT_JSVAR_NO_NAME); // put value back
        jsjcCall(jsvGetBool); // now we have it as a boolean in r0
        jsjcCompareImm(0,  0); // compare with 0
      }
      // parse second argument
      JsVar *oldBlock = jsjcStartBlock();
      if (jit->phase == JSJP_EMIT) {
        DEBUG_JIT("; shortcircuit parse second block\n");
        jsjPopAndUnLock(); // throw away result from first block!
      }
      jsjUnaryExpression();
      __jsjBinaryExpression(precedence);
      if (jit->phase == JSJP_EMIT) { // ensure we convert to a JsVar
        jsjPopNoName(0); // value -> r0
        jsjcPush(0, JSJVT_JSVAR_NO_NAME); // put value back
      }
      JsVar *secondBlock = jsjcStopBlock(oldBlock);
      if (jit->phase == JSJP_EMIT) {
        DEBUG_JIT("; shortcircuit jump\n");
        // if false, jump after true block (if an 'else' we need to jump over the jsjcBranchRelative
        jsjcBranchConditionalRelative((op==LEX_ANDAND) ? JSJAC_EQ : JSJAC_NE, jsvGetStringLength(secondBlock), JSJC_NONE);
        DEBUG_JIT("; shortcircuit second block\n");
        jsjcEmitBlock(secondBlock);
        DEBUG_JIT("; shortcircuit end\n");
      }
      jsvUnLock(secondBlock);
    } else { // else it's a more 'normal' logical expression - just use Maths
      jsjUnaryExpression();
      __jsjBinaryExpression(precedence);
     /*
      if (op==LEX_R_IN) {
        JsVar *av = jsvSkipName(a); // needle
        JsVar *bv = jsvSkipName(b); // haystack
        if (jsvHasChildren(bv)) { // search keys, NOT values
          av = jsvAsArrayIndexAndUnLock(av);
          JsVar *varFound = jspGetVarNamedField( bv, av, true);
          jsvUnLock2(a,varFound);
          a = jsvNewFromBool(varFound!=0);
        } else { // else maybe it's a fake object...
          const JswSymList *syms = jswGetSymbolListForObjectProto(bv);
          if (syms) {
            JsVar *varFound = 0;
            char nameBuf[JSLEX_MAX_TOKEN_LENGTH];
            if (jsvGetString(av, nameBuf, sizeof(nameBuf)) < sizeof(nameBuf))
              varFound = jswBinarySearch(syms, bv, nameBuf);
            bool found = varFound!=0;
            jsvUnLock2(a, varFound);
            if (!found && jsvIsArrayBuffer(bv)) {
              JsVarFloat f = jsvGetFloat(av); // if not a number this will be NaN, f==floor(f) fails
              if (f==floor(f) && f>=0 && f<jsvGetArrayBufferLength(bv))
                found = true;
            }
            a = jsvNewFromBool(found);
          } else { // not built-in, just assume we can't do it
            jsExceptionHere(JSET_ERROR, "Can't use 'in' operator to search a %t", bv);
            jsvUnLock(a);
            a = 0;
          }
        }
        jsvUnLock2(av, bv);
      } else */if (jit->phase == JSJP_EMIT) {  // --------------------------------------------- NORMAL
        bool isIntOp = jsjIsIntOp(op);
        bool isCompare = isIntOp && (precedence==6 || precedence==7);
        int regTmp = jsjcClaimFreeReg();
        JsjValueType typeB = jsjcPop(regTmp); // b -> rT
        bool intA = jsjcGetTopType()==JSJVT_INT, intB = typeB==JSJVT_INT;
        if (intA && intB && isIntOp) {
          jsjcPop(0); // a -> r0
          jsjcMov(1, regTmp); // b -> r1
          jsjcLiteral8(2, op);
          jsjcCall(_jsxIntOp);
          jsjcPush(0, isCompare ? JSJVT_BOOL : JSJVT_INT);
        } else {
          bool compareWithInt = isCompare && intB; // eg. i<10
          if (!compareWithInt) jsjcConvertToJsVar(regTmp, typeB);
          jsjPopAsVar(0); // a -> r0
          jsjcMov(1, regTmp); // b -> r1 (converting r0 could have clobbered r1)
          jsjcLiteral8(2, op);
          if (compareWithInt) {
            jsjcCall(_jsxCompareIntAndUnLock); // unlocks a
            jsjcPush(0, JSJVT_BOOL);
          } else {
            jsjcCall(_jsxMathsOpSkipNamesAndUnLock); // unlocks arguments
            jsjcPush(0, JSJVT_JSVAR_NO_NAME); // push result - a value, not a NAME
          }
        }
        jsjcReturnFreeReg(regTmp);
      }
    }
    precedence = jsjGetBinaryExpressionPrecedence(lex->tk);
  }
}

void jsjBinaryExpression() {
  jsjUnaryExpression();
  __jsjBinaryExpression(0);
}

void jsjConditionalExpression() {
  jsjBinaryExpression();
  if (lex->tk=='?') {
    JSP_ASSERT_MATCH('?');
    if (jit->phase == JSJP_EMIT) {
      /* we handle the condition here because it means the stack level is
      then the same when we capture the true/false blocks as when we emit them */
      DEBUG_JIT("; ternary condition\n");
      jsjPopAsBool(0);
      jsjcCompareImm(0, 0);
    }
    DEBUG_JIT_EMIT("; capture ternary true block\n");
    JsVar *oldBlock = jsjcStartBlock();
    jsjAssignmentExpression();
    if (jit->phase == JSJP_EMIT) jsjPopNoName(0); // we pop to r0 here so we can push after and avoid confusing the stack size checker
    JsVar *trueBlock = jsjcStopBlock(oldBlock);
    JSP_MATCH(':');
    DEBUG_JIT_EMIT("; capture ternary false block\n");
    oldBlock = jsjcStartBlock();
    jsjAssignmentExpression();
    if (jit->phase == JSJP_EMIT) jsjPopNoName(0); // we pop to r0 here so we can push after and avoid confusing the stack size checker
    JsVar *falseBlock = jsjcStopBlock(oldBlock);
    // true block has a jump at the end which depends on the length of the false block!
    int trueBlockLen = jsvGetStringLength(trueBlock) + jsjcGetBranchRelativeLength(jsvGetStringLength(falseBlock));
    if (jit->phase == JSJP_EMIT) {
      DEBUG_JIT("; ternary jump after condition\n");
      // if false, jump after true block (if an 'else' we need to jump over the jsjcBranchRelative
      jsjcBranchConditionalRelative(JSJAC_EQ, trueBlockLen, JSJC_NONE);
      DEBUG_JIT("; ternary true block\n");
      jsjcEmitBlock(trueBlock);
      jsjcBranchRelative(jsvGetStringLength(falseBlock), JSJC_NONE); // jump over false block
      DEBUG_JIT("; ternary false block\n");
      jsjcEmitBlock(falseBlock);
      DEBUG_JIT("; ternary end\n");
      jsjcPush(0, JSJVT_JSVAR_NO_NAME); // push the result (LHS) back on
    }
    jsvUnLock2(trueBlock,falseBlock);
  }
}

/// Parse the RHS of an assignment. In SCAN phase, tell jsjScanAssignAndUnLock if we assigned an int, and if intOp=true (the op keeps an int an int)
static void jsjAssignmentRHS(bool intOp) {
  JsVar *target = jit->scanAssignVar; // var we're assigning to (if SCAN phase)
  jit->scanAssignVar = 0;
  size_t rhsStart = lex->tokenStart;
  bool isInt = intOp && lex->tk==LEX_INT;
  jsjAssignmentExpression();
  jsjScanAssignAndUnLock(target, isInt && lex->tokenLastStart==rhsStart); // RHS was just one int token
}

NO_INLINE void jsjAssignmentExpression() {
  // parse LHS
  jsjConditionalExpression();
  if (!JSJ_PARSING) return;
  if (jsjIsAssignOp(lex->tk)) {
    int op = lex->tk;
    JSP_ASSERT_MATCH(op);
    // Get the maths op for +=/-=/etc
    op = jspConvertAssignmentToOp(op);
    bool intOp = op=='=' || jsjIsIntOp(op);
    jsjAssignmentRHS(intOp);
    if (jit->phase == JSJP_EMIT) {
      int regTmp = jsjcClaimFreeReg();
      JsjValueType rhsType = jsjcPop(regTmp); // pop RHS to regTmp
      int intVar = jsjcGetTopIntVar();
      if (intVar>=0) { // assigning to an int var
        if (rhsType!=JSJVT_INT || !intOp) jsjIntVarError();
        jsjcPop(0); // LHS (current value) -> r0
        jsjcMov(1, regTmp); // RHS -> r1
        if (op=='=') jsjcMov(0, 1);
        else {
          jsjcLiteral8(2, op);
          jsjcCall(_jsxIntOp);
        }
        jsjStoreIntVar(intVar);
        jsjcPush(0, JSJVT_INT); // push the result back on
      } else {
        jsjIntVarCheck();
        jsjcConvertToJsVar(regTmp, rhsType);
        jsjPopAsVar(0); // pop LHS to r0
        jsjcMov(1, regTmp); // RHS -> r1 (converting r0 could have clobbered r1)
        if (op=='=') {
          // this is like jsvReplaceWithOrAddToRoot but it unlocks the RHS for us
          jsjcCall(_jsxAssignment); // JsVar *_jsxAssignment(JsVar *dst, JsVar *src)
        } else {
          jsjcLiteral8(2, op);
          jsjcCall(_jsxMathAssignment); // JsVar *_jsxMathAssignment(JsVar *var, JsVar *rhs, char op)
        }
        jsjcPush(0, JSJVT_JSVAR); // push the result (LHS) back on
      }
      jsjcReturnFreeReg(regTmp);
    }
  }
}

// ',' is allowed to add multiple expressions, this is not allowed in jsjAssignmentExpression
void jsjExpression() {
  while (JSJ_PARSING) {
    jsjAssignmentExpression();
    if (lex->tk!=',') return;
    // if we get a comma, we just unlock this data and parse the next bit...
    if (jit->phase == JSJP_EMIT)
      jsjPopAndUnLock();
    JSP_ASSERT_MATCH(',');
  }
}

// Returns true if isFunctionRoot and we had a RETURN statement (so we definitely already returned;
bool jsjBlockNoBrackets() {
  // if isFunctionRoot we're at the root scope
  bool hadReturn = false;
  while (lex->tk && lex->tk!='}' && JSJ_PARSING) {
    if (lex->tk == LEX_R_RETURN)
      hadReturn = true;
    jsjStatement();
  }
  return hadReturn;
}

void jsjBlock() {
  JSP_MATCH('{');
  jsjBlockNoBrackets();
  JSP_MATCH('}');
}

void jsjStatementVar() {
  assert(lex->tk==LEX_R_VAR || lex->tk==LEX_R_LET || lex->tk==LEX_R_CONST);
  // FIXME: Ignore block scoping for now
  LEX_TYPES declType = lex->tk;
  jslGetNextToken();
  bool hasComma = true; // for first time in loop
  while (hasComma && lex->tk == LEX_ID && JSJ_PARSING) {
    // Get the name
    JsVar *name = jslGetTokenValueAsVar();
    JSP_ASSERT_MATCH(LEX_ID);
    bool hasInitialiser = lex->tk == '=';
    int intVar = (jit->phase == JSJP_EMIT) ? jsjGetIntVarIndex(name) : -1;
    /* create the variable locally, and in our var table. If we're emitting now
    and there's no initial value (or it's an int var), we don't need to do anything */
    if ((hasInitialiser && intVar<0) || jit->phase != JSJP_EMIT)
      jsvUnLock(jsjFactorIDAndUnLock(name, declType));
    else
      jsvUnLock(name);
    if (hasInitialiser) { // sort out initialiser
      DEBUG_JIT_EMIT("; Variable's initialiser\n");
      JSP_ASSERT_MATCH('=');
      jsjAssignmentRHS(true);
      if (intVar>=0) {
        if (jsjcPop(0)!=JSJVT_INT) jsjIntVarError();
        jsjStoreIntVar(intVar);
      } else if (jit->phase == JSJP_EMIT) {
        // _jsxVarInitialAssign(r0:var, r1:isConstant, r2:initialValue)
        jsjPopAsVar(4); // r2 -> initial value
        jsjPopAsVar(0); // r0 -> variable (from jsjFactorIDAndUnLock)
        jsjcLiteral8(1, (declType==LEX_R_CONST)?1:0); // r1 -> if we're a constant
        jsjcMov(2, 4); // b -> r2 (converting r0 could have clobbered r1)
        jsjcCall(_jsxVarInitialAssign); // set the var's initial value
      }
    }
    hasComma = lex->tk == ',';
    if (hasComma) JSP_ASSERT_MATCH(',');
  }
}

void jsjStatementIf() {
  JSP_ASSERT_MATCH(LEX_R_IF);
  DEBUG_JIT_EMIT("; IF condition\n");
  JSP_MATCH('(');
  jsjExpression();
  if (jit->phase == JSJP_EMIT) {
    jsjPopAsBool(0);
    jsjcCompareImm(0, 0);
  }
  JSP_MATCH(')');

  DEBUG_JIT_EMIT("; capture IF true block\n");
  JsVar *oldBlock = jsjcStartBlock();
  jsjBlockOrStatement();
  JsVar *trueBlock = jsjcStopBlock(oldBlock);
  JsVar *falseBlock = 0;

  if (lex->tk==LEX_R_ELSE) {
    JSP_ASSERT_MATCH(LEX_R_ELSE);
    DEBUG_JIT_EMIT("; capture IF false block\n");
    oldBlock = jsjcStartBlock();
    jsjBlockOrStatement();
    falseBlock = jsjcStopBlock(oldBlock);
  }
  if (jit->phase == JSJP_EMIT) {
    DEBUG_JIT("; IF jump after condition\n");
    // if false, jump after true block (if an 'else' we need to jump over the jsjcBranchRelative
    // true block has a jump at the end (if an 'else') and the size of that jump instr can change
    int trueBlockLen = jsvGetStringLength(trueBlock) + (falseBlock?jsjcGetBranchRelativeLength(jsvGetStringLength(falseBlock)):0);
    jsjcBranchConditionalRelative(JSJAC_EQ, trueBlockLen, JSJC_NONE);
    DEBUG_JIT("; IF true block\n");
    jsjcEmitBlock(trueBlock);
    if (falseBlock) {
      jsjcBranchRelative(jsvGetStringLength(falseBlock), JSJC_NONE); // jump over false block
      DEBUG_JIT("; IF false block\n");
      jsjcEmitBlock(falseBlock);
    }
    DEBUG_JIT("; IF end\n");
  }
  jsvUnLock2(trueBlock,falseBlock);
}

void jsjStatementFor() {
  JSP_ASSERT_MATCH(LEX_R_FOR);
  JSP_MATCH('(');
  // we could have 'for (;;)' - so don't munch up our semicolon if that's all we have
  // Parse initialiser - we always run this so march right in and create code
  DEBUG_JIT_EMIT("; FOR initialiser\n");
  if (lex->tk != ';')
    jsjStatement();
  JSP_MATCH(';');
  // Condition - we run this first time, so we go straight through here, but save the position so we can jump back here
  // after the main loop
  int codePosCondition = jsjcGetByteCount();
  DEBUG_JIT_EMIT("; FOR condition\n");
  bool hasCondition = lex->tk != ';';
  if (hasCondition) {
    jsjExpression(); // condition
    if (jit->phase == JSJP_EMIT) {
      jsjPopAsBool(0);
      jsjcCompareImm(0, 0);
    }
    // We add a jump to the end after we've parsed everything and know the size
  }
  JSP_MATCH(';');
  DEBUG_JIT_EMIT("; Parsing FOR Iterator block\n");
  JsVar *oldBlock = jsjcStartBlock();
  if (lex->tk != ')')  { // we could have 'for (;;)'
    jsjExpression(); // iterator
    if (jit->phase == JSJP_EMIT) {
      jsjPopAndUnLock();
    }
  }
  JsVar *iteratorBlock = jsjcStopBlock(oldBlock);
  JSP_MATCH(')'); // FIXME: clean up on exit
  // Now parse the actual code to execute
  DEBUG_JIT_EMIT("; Parsing FOR Main block\n");
  oldBlock = jsjcStartBlock();
  jsjBlockOrStatement();
  JsVar *mainBlock = jsjcStopBlock(oldBlock);
  DEBUG_JIT_EMIT("; Branch OVER main block to END\n");
  // Now figure out the jump length and jump (if condition is false)
  if (jit->phase == JSJP_EMIT) {
    if (hasCondition) // if no condition (`for (;;)`) we don't jump out
      jsjcBranchConditionalRelative(JSJAC_EQ, jsvGetStringLength(iteratorBlock) + jsvGetStringLength(mainBlock) + 4, JSJC_FORCE_4BYTE);
    DEBUG_JIT_EMIT("; FOR Main block\n");
    jsjcEmitBlock(mainBlock);
    DEBUG_JIT_EMIT("; FOR Iterator block\n");
    jsjcEmitBlock(iteratorBlock);
    // after the iterator, jump back to condition
    DEBUG_JIT_EMIT("; FOR jump back to condition\n");
    jsjcBranchRelative(codePosCondition - (jsjcGetByteCount()+4), JSJC_FORCE_4BYTE);
    DEBUG_JIT_EMIT("; FOR end\n");
  }
  jsvUnLock2(mainBlock, iteratorBlock);
}

void jsjStatementDoOrWhile(bool isWhile) {
  int codePosStart = jsjcGetByteCount();
  if (isWhile) { // while loop
    JSP_ASSERT_MATCH(LEX_R_WHILE);
    DEBUG_JIT_EMIT("; WHILE condition\n");
    JSP_MATCH('(');
    jsjExpression();
    if (jit->phase == JSJP_EMIT) {
      // do this here so our stack counter stays at the right level
      jsjPopAsBool(0);
      jsjcCompareImm(0, 0);
    }
    JSP_MATCH(')');
    DEBUG_JIT_EMIT("; Parsing WHILE main block\n");
    JsVar *oldBlock = jsjcStartBlock();
    jsjBlockOrStatement();
    JsVar *mainBlock = jsjcStopBlock(oldBlock);
    if (jit->phase == JSJP_EMIT) {
      DEBUG_JIT_EMIT("; WHILE condition jump\n");
      jsjcBranchConditionalRelative(JSJAC_EQ, jsvGetStringLength(mainBlock) + 4, JSJC_FORCE_4BYTE);
      DEBUG_JIT_EMIT("; WHILE Main block\n");
      jsjcEmitBlock(mainBlock);
      DEBUG_JIT_EMIT("; WHILE jump back to condition\n");
      jsjcBranchRelative(codePosStart - (jsjcGetByteCount()+4), JSJC_FORCE_4BYTE);
    }
    jsvUnLock(mainBlock);
  } else { // do..while loop
    JSP_ASSERT_MATCH(LEX_R_DO);
    DEBUG_JIT_EMIT("; DO Main block\n");
    jsjBlockOrStatement();
    JSP_ASSERT_MATCH(LEX_R_WHILE);
    DEBUG_JIT_EMIT("; DO condition\n");
    JSP_MATCH('(');
    jsjExpression();
    JSP_MATCH(')');
    if (jit->phase == JSJP_EMIT) {
      jsjPopAsBool(0);
      jsjcCompareImm(0, 0);
      jsjcBranchConditionalRelative(JSJAC_NE, codePosStart - (jsjcGetByteCount()+4), JSJC_FORCE_4BYTE);
    }
  }
}

void jsjStatement() {
  if (lex->tk==LEX_ID ||
      lex->tk==LEX_INT ||
      lex->tk==LEX_FLOAT ||
      lex->tk==LEX_STR ||
      lex->tk==LEX_TEMPLATE_LITERAL ||
      lex->tk==LEX_REGEX ||
      lex->tk==LEX_R_NEW ||
      lex->tk==LEX_R_NULL ||
      lex->tk==LEX_R_UNDEFINED ||
      lex->tk==LEX_R_TRUE ||
      lex->tk==LEX_R_FALSE ||
      lex->tk==LEX_R_THIS ||
      lex->tk==LEX_R_DELETE ||
      lex->tk==LEX_R_TYPEOF ||
      lex->tk==LEX_R_VOID ||
      lex->tk==LEX_R_SUPER ||
      lex->tk==LEX_PLUSPLUS ||
      lex->tk==LEX_MINUSMINUS ||
      lex->tk=='!' ||
      lex->tk=='-' ||
      lex->tk=='+' ||
      lex->tk=='~' ||
      lex->tk=='[' ||
      lex->tk=='(') {
    /* Execute a simple statement that only contains basic arithmetic... */
    jsjExpression();
    if (jit->phase == JSJP_EMIT)
      jsjPopAndUnLock();
  } else if (lex->tk=='{') {
    /* A block of code */
    jsjBlock();
  } else if (lex->tk==';') {
    JSP_ASSERT_MATCH(';');/* Empty statement - to allow things like ;;; */
  } else if (lex->tk==LEX_R_VAR ||
            lex->tk==LEX_R_LET ||
            lex->tk==LEX_R_CONST) {
    return jsjStatementVar();
  } else if (lex->tk==LEX_R_IF) {
    return jsjStatementIf();
  } else if (lex->tk==LEX_R_DO || lex->tk==LEX_R_WHILE) {
    return jsjStatementDoOrWhile(lex->tk==LEX_R_WHILE);
  } else if (lex->tk==LEX_R_FOR) {
    return jsjStatementFor();
  /*} else if (lex->tk==LEX_R_TRY) {
    return jsjStatementTry();*/
  } else if (lex->tk==LEX_R_RETURN) {
    JSP_ASSERT_MATCH(LEX_R_RETURN);
    if (lex->tk != ';' && lex->tk != '}') {
      jsjExpression();
      DEBUG_JIT_EMIT("; RETURN r0\n");
      if (jit->phase == JSJP_EMIT) jsjPopNoName(0); // a -> r0, we only want the value, so skip the name if there was one
    } else {
      DEBUG_JIT_EMIT("; RETURN undefined\n");
      if (jit->phase == JSJP_EMIT) jsjcLiteral32(0, 0);
    }
    if (jit->phase == JSJP_EMIT) jsjFunctionReturn(true/*isReturnStatement*/);
/*} else if (lex->tk==LEX_R_THROW) {
  } else if (lex->tk==LEX_R_FUNCTION) {
  } else if (lex->tk==LEX_R_CONTINUE) {
    JSP_ASSERT_MATCH(LEX_R_CONTINUE);
  } else if (lex->tk==LEX_R_BREAK) {
    JSP_ASSERT_MATCH(LEX_R_BREAK);
    if (JSP_SHOULD_EXECUTE) {
  } else if (lex->tk==LEX_R_SWITCH) {
    return jsjStatementSwitch();*/
  } else JSP_MATCH(LEX_EOF);
}

// The body of an if/loop - which may not be executed
void jsjBlockOrStatement() {
  jsjRegionStart();
  if (lex->tk=='{') {
    jsjBlock();
  } else {
    jsjStatement();
    if (lex->tk==';') JSP_ASSERT_MATCH(';');
    // FIXME pop?
  }
  jsjRegionEnd();
}

JsVar *jsjParseFunction() {
  JsExecFlags oldExec = execInfo.execute;
  JsjInfo _jit;
  jsjcStart(&_jit);
  // FIXME: I guess we need to create a function execution scope and unpack parameters?
  // Maybe we could use jspeFunctionCall to do all this for us (not creating a native function but a 'normal' one
  // with native function code...
  // Function init code
  jsjFunctionStart();
  // Parse the function
  size_t codeStartPosition = lex->tokenStart; // otherwise we include 'jit' too!
  jit->phase = JSJP_SCAN; DEBUG_JIT("; ============ SCAN PHASE\n");
  jsjBlockNoBrackets();
  jsjScanEnd();
  if (JSJ_PARSING) { // if no error, re-parse and create code
    jslSeekTo(codeStartPosition);
    jit->phase = JSJP_EMIT; DEBUG_JIT("; ============ EMIT PHASE\n");
    bool hadReturnStatement = jsjBlockNoBrackets(true);
    // if this block had a return in it (eg not behind 'if'/etc), hadReturnStatement=true
    // if so, we can skip adding a return statement
    if (!hadReturnStatement) {
      DEBUG_JIT_EMIT("; END of function - return undefined\n");
      jsjcLiteral32(0, 0);
      jsjFunctionReturn(false/*isReturnStatement*/);
    } else {
      jit->stackDepth -= jit->varCount; // jsjFunctionReturn would have pulled these off the stack anyway
    }
  }
  JsVar *v = jsjcStop();
  JsVar *exception = jspGetException();
  execInfo.execute = oldExec; // restore exec state
  if (!exception) return v;
  // We had an error - don't return half-complete code
  jsiConsolePrintf("JIT %v\n", exception);
  if (jsvIsObject(exception)) {
    JsVar *stackTrace = jsvObjectGetChildIfExists(exception, "stack");
    if (stackTrace) {
      jsiConsolePrintStringVar(stackTrace);
      jsvUnLock(stackTrace);
    }
  }
  jsvUnLock2(exception, v);
  return 0;
}

JsVar *jsjEvaluateVar(JsVar *str) {
  JsLex lex;
  assert(jsvIsString(str));
  JsLex *oldLex = jslSetLex(&lex);
  jslInit(str);
  JsjInfo _jit;
  jsjcStart(&_jit);
  // Function init code
  jsjFunctionStart();
  // Parse the expression
  JslCharPos codeStartPosition;
  jslCharPosFromLex(&codeStartPosition);
  jit->phase = JSJP_SCAN;
  jsjExpression();
  jsjScanEnd();
  if (JSJ_PARSING) { // if no error, re-parse and create code
    jslSeekToP(&codeStartPosition);
    jslCharPosFree(&codeStartPosition);
    jit->phase = JSJP_EMIT;
    jsjExpression();
    jsjPopNoName(0); // a -> r0, we only want the value, so skip the name if there was one
    jsjFunctionReturn(false/*isReturnStatement*/);
  }
  JsVar *v = jsjcStop();
  jslKill();
  jslSetLex(oldLex);
  return v;
}

JsVar *jsjEvaluate(const char *str) {
  JsVar *evCode;
  evCode = jsvNewNativeString((char*)str, strlen(str));
  if (!evCode) return 0;
  JsVar *v = 0;
  if (!jsvIsMemoryFull())
    v = jsjEvaluateVar(evCode);
  jsvUnLock(evCode);

  return v;
}

#endif /*#ifdef ESPR_JIT*/
