// JIT edge-case and stress tests - QEMU and real board
// Exercises the code paths the small feature tests (jit_compare.js) don't reach:
// long branches, big data area, deep JIT stack, exceptions, floats, recursion,
// timers, leaks. Paste into the console or upload with the Web IDE.
// The tests run from a timer after the upload has finished - running them during the upload
// blocks the console and the Web IDE gives up with 'Prompt not detected'.
E.setFlags({jitDebug:0});
print(process.env);

var pass = 0, fail = 0, skip = 0;
// The big-code tests need a lot of JsVars while the JIT compiles (code blocks + contiguous flat string).
// Each one checks the free JsVars just before it runs and is skipped if there aren't enough
var mem = process.memory();
print("Memory " + JSON.stringify(mem));
function bigTest(name, need, f) {
  queue(function() {
    var free = process.memory().free; // also runs a garbage collection
    if (free < need) { skip++; print("SKIP " + name + "  (needs >= " + need + " free JsVars, have " + free + ")"); }
    else f();
  });
}
function report(name, ok, info) {
  if (ok) pass++; else fail++;
  print((ok ? "PASS " : "FAIL ") + name + (info ? "  " + info : ""));
}
function isJit(f) { return f.toString().indexOf("[JIT]")>=0; }
function run(f, args) {
  try { return JSON.stringify(f.apply(undefined, args||[])); } catch (e) { return "EXC " + e; }
}
// Compile body with and without "jit", compare results. expectJit=false: JIT must refuse it (fallback)
// excOnly: only check that both throw (the JIT's error messages can differ from the interpreter's)
function check(name, params, body, args, expectJit, excOnly) {
  if (expectJit===undefined) expectJit = true;
  var fNormal = eval("(function("+params+"){" + body + "})");
  var fJit    = eval("(function("+params+"){'jit';" + body + "})");
  var exp = run(fNormal, args), got = run(fJit, args);
  if (excOnly && exp.substr(0,4)=="EXC " && got.substr(0,4)=="EXC ") exp = got;
  var j = isJit(fJit);
  report(name, exp===got && j===expectJit,
    (j===expectJit ? "" : (j ? "(JIT compiled, expected fallback) " : "(not JIT compiled) ")) +
    (exp===got ? "" : "expected=" + exp + " got=" + got));
}
var tests = [];
function queue(f, name) { tests.push({f:f, name:name}); }
/* When the interpreter itself runs out of stack, Espruino throws 'Too much recursion' AND interrupts
the execution - try/catch can't catch that, the step just stops. So the next step is scheduled first,
and a step that didn't finish is reported here: stopped cleanly, the board didn't crash. */
var current;
function runNext() {
  if (current) { pass++; print("PASS " + current + "  (stopped by 'Too much recursion', no crash)"); }
  current = undefined;
  var t = tests.shift();
  if (!t) return;
  setTimeout(runNext, 10);
  current = t.name;
  try { t.f(); } catch (e) { fail++; print("FAIL " + (t.name||"step") + "  uncaught " + e); }
  current = undefined;
}
function repeat(s, n) { var r = ""; while (n--) r += s; return r; }

// ---------------------------------------------------- big code / data area
// 'n' statements of ~70 bytes code each: 70 -> ~5KB, more than the conditional branch range on
// Xtensa (BEQZ +-2KB) and RISC-V (BEQ +-4KB), so the JIT must use a long branch (inverted B + J/JAL)
// if-body bigger than the branch range -> long conditional branch
bigTest("longBranchIf", 1500, function() {
  check("longBranchIf", "a", "var s=0; if (a) {" + repeat("s+=1;", 70) + "} return s;", [1]); });
bigTest("longBranchIfSkip", 1500, function() {
  check("longBranchIfSkip", "a", "var s=0; if (a) {" + repeat("s+=1;", 70) + "} return s;", [0]); });
// loop with a big body -> long exit branch and long jump back
bigTest("longLoop", 1500, function() {
  check("longLoop", "", "var s=0; for (var i=0;i<3;i++) {" + repeat("s+=i;", 70) + "} return s;"); });
// string offsets > 2047 (ADDMI path): 3 strings of 1100 chars -> the 3rd is at offset 2200.
// Few statements, so the code + data block stays small (~3.5KB) - 100 short strings needed ~8KB
// contiguous memory, which a fragmented heap without PSRAM often doesn't have
var str1100 = repeat("abcdefghijk", 100);
bigTest("manyStrings", 1500, function() {
  check("manyStrings", "", "var s='';" + repeat("s+='" + str1100 + "';", 3) + "return s.length+s.substr(2195,10);"); });
// many 32 bit literals -> data area > 1KB (L32I via computed address). 300 statements are ~20KB
// of code - too much for boards without PSRAM (out of memory while compiling)
bigTest("manyLiterals", 6000, function() {
  var lits = ""; for (var k=0;k<300;k++) lits += "s+=" + (100000+k) + ";";
  check("manyLiterals", "", "var s=0;" + lits + "return s;"); });

// ---------------------------------------------------- JIT stack depth (64 slots on Xtensa)
function nest(n) { return repeat("(1+", n) + "1" + repeat(")", n); }
queue(function() { check("deepStack20", "", "return " + nest(20) + ";"); }, "deepStack20");
queue(function() { check("deepStack40", "", "return " + nest(40) + ";"); }, "deepStack40");
// Deeper nesting is tested in jit_deepnest.js (C stack check in jsjFactor).
// Fill the JIT stack with variables instead (each var takes one slot, no recursion):
// more than 64 slots -> must fall back to the interpreter on Xtensa, result still right
// (on ARM this compiles: there is no fixed limit)
var manyVars = "var "; for (var k=0;k<70;k++) manyVars += (k?",":"") + "v"+k+"="+k;
queue(function() {
if (process.env.BOARD.indexOf("ESP32")>=0)
  check("manyVars70 (fallback)", "", manyVars + "; return v0+v69;", [], false);
check("manyVars50", "", manyVars.split(",").slice(0,50).join(",") + "; return v0+v49;");
});

// ---------------------------------------------------- exceptions inside JIT code
queue(function() {
check("excUndefinedFn", "", "return noSuchFunction(1);", [], true, true);
check("excUndefinedVar", "", "return noSuchVar+1;", [], true, true);
// the JIT throws 'Field or method "b" does not already exist...' instead of the interpreter's TypeError
check("excMember", "", "var a; return a.b;", [], true, true);
});
// Leak check: all variables exist before measuring, the 1st round absorbs one-time allocations.
// A leak per call shows as >= n JsVars/heap bytes in the 2nd round - allow a few JsVars for the
// measuring itself (process.memory() runs a garbage collection). JsVars and heap are measured in
// separate rounds, as ESP32.getState() allocates JsVars itself.
function leakCheck(name, f, n) {
  var i, m0 = 0, m1 = 0, m2 = 0, h1 = 0, h2 = 0, hasHeap = typeof ESP32!=="undefined";
  m0 = process.memory().free;
  for (i=0;i<n;i++) f(i);
  m1 = process.memory().free;
  for (i=0;i<n;i++) f(i);
  m2 = process.memory().free;
  if (hasHeap) {
    h1 = ESP32.getState().freeHeap;
    for (i=0;i<n;i++) f(i);
    h2 = ESP32.getState().freeHeap;
  }
  report(name, (m1-m2)<=4 && (m1-m2)<n/10 && (!hasHeap || Math.abs(h1-h2)<256),
    "JsVars free " + m0 + " -> " + m1 + " -> " + m2 + (hasHeap ? "  heap " + h1 + " -> " + h2 : "  (heap: no ESP32 object)"));
}
// JIT code still works after exceptions, and nothing leaks
queue(function() {
  var fJit = eval("(function(){'jit';return noSuchFunction(1);})");
  var fOk = eval("(function(a){'jit';return a+1;})");
  leakCheck("excNoLeak", function(){ run(fJit); }, 50);
  report("excStillWorks", fOk(41)===42);
});

// ---------------------------------------------------- floats (64 bit values in register pairs)
// jsjit.c (ARM too) can't compile native calls with one int/float argument ('Unknown arg typoe')
// -> the function must fall back to the interpreter
queue(function() {
check("floatSqrt (fallback)", "", "return Math.sqrt(2);", [], false);
check("floatSin (fallback)", "", "return Math.sin(1)*2.5;", [], false);
check("floatPow", "", "return Math.pow(2, 0.5);");
check("floatAdd", "", "return 0.1+0.2;");
check("floatArg", "a,b", "return a*b+0.5;", [1.25, 3]);
check("floatMixed", "", "var a=3; return a/2 + Math.pow(a, 1.5) - 0.25*a;");
});

// ---------------------------------------------------- arguments / recursion (register windows)
queue(function() {
check("args7", "a,b,c,d,e,f,g", "return a+b*c-d+e*f-g;", [1,2,3,4,5,6,7]);
fibN = eval("(function(n){return n<2?n:fibN(n-1)+fibN(n-2);})");
fibJ = eval("(function(n){'jit';return n<2?n:fibJ(n-1)+fibJ(n-2);})");
report("recursionFib15", isJit(fibJ) && fibJ(15)===fibN(15), "got " + fibJ(15) + " expected " + fibN(15));
sumJ = eval("(function(n){'jit';return n>0 ? n+sumJ(n-1) : 0;})");
// 10 levels must work on every board (C3: 15KB C stack only fits ~15-20 JIT levels)
var r10 = run(sumJ, [10]);
report("recursionDepth10", isJit(sumJ) && r10==="55", "got " + r10);
});
// deeper: each in its own step, as 'Too much recursion' may stop the step (see runNext)
queue(function() {
  var r20 = run(sumJ, [20]);
  report("recursionDepth20", isJit(sumJ) && (r20==="210" || r20.indexOf("Too much recursion")>=0), "got " + r20);
}, "recursionDepth20");
queue(function() {
  // 40 levels may already be too deep for the C stack - but it must not crash
  var r40 = run(sumJ, [40]);
  report("recursionDepth40", isJit(sumJ) && (r40==="820" || r40.indexOf("Too much recursion")>=0), "got " + r40);
}, "recursionDepth40");
queue(function() {
  // far too deep: must stop with an exception, no crash
  var r500 = run(sumJ, [500]);
  report("recursionDepth500", r500.indexOf("Too much recursion")>=0, "got " + r500.substr(0,60));
}, "recursionDepth500");
queue(function() {
  // and JIT code still works afterwards
  report("recursionAfterDeep", sumJ(10)===55, "got " + run(sumJ, [10]));
});

// ---------------------------------------------------- leaks over many calls
queue(function() {
leakCheck("leak500calls", eval("(function(a){'jit';var s=''; for (var i=0;i<5;i++) s+=a+i; return [s, {x:a}];})"), 500);
});

// ---------------------------------------------------- JIT functions as timer callbacks
var timerResult = [];
queue(function() {
  setTimeout(eval("(function(){'jit';timerResult.push('timeout');})"), 10);
  var iv = setInterval(eval("(function(){'jit';timerResult.push(timerResult.length);})"), 20);
  setTimeout(function() {
    clearInterval(iv);
    report("timerCallbacks", timerResult[0]==="timeout" && timerResult.length>=3, JSON.stringify(timerResult));
    print("Passed " + pass + ", failed " + fail + ", skipped " + skip);
  }, 300);
});
setTimeout(function() {
  print("Board " + process.env.BOARD + ", " + tests.length + " steps");
  runNext();
}, 500);
