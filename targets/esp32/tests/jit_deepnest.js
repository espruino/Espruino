// JIT deep nesting test - checks the C stack check in jsjFactor() (jit-stack-check.patch)
// QEMU and real board. Paste into the console or upload with the Web IDE.
// Without the patch, deep '(' nesting overflows the C stack while JIT-compiling (crash, ~60+ levels on ESP32).
// With the patch, the JIT prints "JIT ... Too much recursion" and the function runs interpreted.
// Expected: every line PASS, no crash; deep cases are reported as "(fallback)".
E.setFlags({jitDebug:0});
print(process.env);

var pass = 0, fail = 0;
function report(name, ok, info) {
  if (ok) pass++; else fail++;
  print((ok ? "PASS " : "FAIL ") + name + (info ? "  " + info : ""));
}
function isJit(f) { return f.toString().indexOf("[JIT]")>=0; }
function run(f) {
  try { return JSON.stringify(f()); } catch (e) { return "EXC " + e; }
}
function repeat(s, n) { var r = ""; while (n--) r += s; return r; }
// Compare interpreted vs "jit" - the result must match, JIT or fallback both OK.
// If the interpreter itself runs out of stack, both must throw.
function check(name, expr) {
  var fNormal = eval("(function(){return " + expr + ";})");
  var fJit    = eval("(function(){'jit';return " + expr + ";})");
  var exp = run(fNormal), got = run(fJit);
  var bothExc = exp.substr(0,4)=="EXC " && got.substr(0,4)=="EXC ";
  report(name, exp===got || bothExc,
    (isJit(fJit) ? "(JIT)" : "(fallback)") +
    (bothExc ? " both throw" : "") +
    (exp===got || bothExc ? "" : " expected=" + exp + " got=" + got));
}

// ---- '(' only: one JIT stack slot, so only the C stack limits the depth
[10, 20, 40, 60, 80, 100].forEach(function(n) {
  check("parens" + n, repeat("(", n) + "1" + repeat(")", n));
});

// ---- '(' inside an expression: (1+(1+(...))) also uses JIT stack slots (64 on Xtensa)
[20, 40, 100].forEach(function(n) {
  check("parensAdd" + n, repeat("(1+", n) + "1" + repeat(")", n));
});

// ---- '[' and '{': each level claims one of r4..r7, so >4 levels fall back
// ("JIT: too many registers needed") before the stack check can trigger - must not crash
[4, 5, 100].forEach(function(n) {
  check("array" + n, repeat("[", n) + "1" + repeat("]", n));
  check("object" + n, repeat("{a:", n) + "1" + repeat("}", n));
});

// ---- still alive and still JIT-capable after the deep cases?
var fAfter = eval("(function(){'jit';var s=0;for(var i=0;i<10;i++)s+=i;return s;})");
report("jitAfterDeep", fAfter()===45 && isJit(fAfter), isJit(fAfter) ? "" : "(not JIT compiled)");

print("---- " + pass + " passed, " + fail + " failed");
