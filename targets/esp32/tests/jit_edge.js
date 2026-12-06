// JIT edge-case and stress tests - QEMU and real board
// Exercises the code paths the small feature tests (jit_compare.js) don't reach:
// long branches, big data area, deep JIT stack, exceptions, floats, recursion,
// timers, leaks. Paste into the console or upload with the Web IDE.
E.setFlags({jitDebug:0});
print(process.env);

var pass = 0, fail = 0, skip = 0;
// Boards without PSRAM (e.g. ESP32-WROOM) only have ~2000 JsVars: the big-code tests need several
// thousand (code string + contiguous flat string) - skip them there instead of running out of memory
var mem = process.memory();
print("Memory " + JSON.stringify(mem));
var BIGTESTS = mem.free >= 6000;
function skipped(name) { skip++; print("SKIP " + name + "  (needs >= 6000 free JsVars, have " + mem.free + ")"); }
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
function repeat(s, n) { var r = ""; while (n--) r += s; return r; }

// ---------------------------------------------------- big code / data area
if (BIGTESTS) {
// if-body > 2KB of code -> long conditional branch (B<!c>Z + J)
check("longBranchIf", "a", "var s=0; if (a) {" + repeat("s+=1;", 150) + "} return s;", [1]);
check("longBranchIfSkip", "a", "var s=0; if (a) {" + repeat("s+=1;", 150) + "} return s;", [0]);
// loop with a big body -> long exit branch and long jump back
check("longLoop", "", "var s=0; for (var i=0;i<3;i++) {" + repeat("s+=i;", 120) + "} return s;");
// many 32 bit literals -> data area > 1KB (L32I via computed address)
var lits = ""; for (var k=0;k<300;k++) lits += "s+=" + (100000+k) + ";";
check("manyLiterals", "", "var s=0;" + lits + "return s;");
// many strings -> string offsets > 2047 (ADDMI path)
check("manyStrings", "", "var s='';" + repeat("s+='abcdefghijklmnopqrstuvwxyz';", 100) + "return s.length+s.substr(0,5);");
lits = undefined; // free the 300 literals again
} else ["longBranchIf", "longBranchIfSkip", "longLoop", "manyLiterals", "manyStrings"].forEach(skipped);

// ---------------------------------------------------- JIT stack depth (64 slots on Xtensa)
function nest(n) { return repeat("(1+", n) + "1" + repeat(")", n); }
check("deepStack20", "", "return " + nest(20) + ";");
check("deepStack40", "", "return " + nest(40) + ";");
// Don't nest much deeper: jsjit.c has no C stack check (jspCheckStackPosition) and needs
// ~300 bytes of C stack per nesting level on ESP32 - nest(80) overflows the 25KB task stack.
// Fill the JIT stack with variables instead (each var takes one slot, no recursion):
// more than 64 slots -> must fall back to the interpreter on Xtensa, result still right
// (on ARM this compiles: there is no fixed limit)
var manyVars = "var "; for (var k=0;k<70;k++) manyVars += (k?",":"") + "v"+k+"="+k;
if (process.env.BOARD.indexOf("ESP32")>=0)
  check("manyVars70 (fallback)", "", manyVars + "; return v0+v69;", [], false);
check("manyVars50", "", manyVars.split(",").slice(0,50).join(",") + "; return v0+v49;");

// ---------------------------------------------------- exceptions inside JIT code
check("excUndefinedFn", "", "return noSuchFunction(1);", [], true, true);
check("excUndefinedVar", "", "return noSuchVar+1;", [], true, true);
// the JIT throws 'Field or method "b" does not already exist...' instead of the interpreter's TypeError
check("excMember", "", "var a; return a.b;", [], true, true);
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
(function() {
  var fJit = eval("(function(){'jit';return noSuchFunction(1);})");
  var fOk = eval("(function(a){'jit';return a+1;})");
  leakCheck("excNoLeak", function(){ run(fJit); }, 50);
  report("excStillWorks", fOk(41)===42);
})();

// ---------------------------------------------------- floats (64 bit values in register pairs)
// jsjit.c (ARM too) can't compile native calls with one int/float argument ('Unknown arg typoe')
// -> the function must fall back to the interpreter
check("floatSqrt (fallback)", "", "return Math.sqrt(2);", [], false);
check("floatSin (fallback)", "", "return Math.sin(1)*2.5;", [], false);
check("floatPow", "", "return Math.pow(2, 0.5);");
check("floatAdd", "", "return 0.1+0.2;");
check("floatArg", "a,b", "return a*b+0.5;", [1.25, 3]);
check("floatMixed", "", "var a=3; return a/2 + Math.pow(a, 1.5) - 0.25*a;");

// ---------------------------------------------------- arguments / recursion (register windows)
check("args7", "a,b,c,d,e,f,g", "return a+b*c-d+e*f-g;", [1,2,3,4,5,6,7]);
fibN = eval("(function(n){return n<2?n:fibN(n-1)+fibN(n-2);})");
fibJ = eval("(function(n){'jit';return n<2?n:fibJ(n-1)+fibJ(n-2);})");
report("recursionFib15", isJit(fibJ) && fibJ(15)===fibN(15), "got " + fibJ(15) + " expected " + fibN(15));
sumJ = eval("(function(n){'jit';return n>0 ? n+sumJ(n-1) : 0;})");
report("recursionDepth40", isJit(sumJ) && sumJ(40)===820, "got " + sumJ(40));

// ---------------------------------------------------- leaks over many calls
leakCheck("leak500calls", eval("(function(a){'jit';var s=''; for (var i=0;i<5;i++) s+=a+i; return [s, {x:a}];})"), 500);

// ---------------------------------------------------- JIT functions as timer callbacks
var timerResult = [];
setTimeout(eval("(function(){'jit';timerResult.push('timeout');})"), 10);
var iv = setInterval(eval("(function(){'jit';timerResult.push(timerResult.length);})"), 20);
setTimeout(function() {
  clearInterval(iv);
  report("timerCallbacks", timerResult[0]==="timeout" && timerResult.length>=3, JSON.stringify(timerResult));
  print("Passed " + pass + ", failed " + fail + ", skipped " + skip);
}, 300);
