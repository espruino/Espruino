// JIT benchmark - interpreted vs. JIT, QEMU and real board
// In QEMU only the ratio means something, the absolute times only on a real board.
// Paste into the console or upload with the Web IDE.
E.setFlags({jitDebug:0});
print(process.env);

var ONQEMU = process.env.BOARD.indexOf("QEMU")>=0;
var REPEAT = ONQEMU ? 3 : 20; // calls per benchmark
var LEDPIN = (typeof LED1!=="undefined") ? LED1 : undefined; // set to a pin to include digitalWrite
function benchHelper(x) { return x+1; }

function bench(name, params, body, args) {
  var fNormal = eval("(function("+params+"){" + body + "})");
  var fJit    = eval("(function("+params+"){'jit';" + body + "})");
  if (fJit.toString().indexOf("[JIT]")<0) { print("SKIP " + name + " (not JIT compiled)"); return; }
  var r1 = fNormal.apply(undefined, args||[]), r2 = fJit.apply(undefined, args||[]);
  if (JSON.stringify(r1)!==JSON.stringify(r2)) { print("FAIL " + name + " results differ " + r1 + " / " + r2); return; }
  var t = getTime();
  for (var i=0;i<REPEAT;i++) fNormal.apply(undefined, args||[]);
  var ti = getTime()-t;
  t = getTime();
  for (i=0;i<REPEAT;i++) fJit.apply(undefined, args||[]);
  var tj = getTime()-t;
  print(name + ": interpreted " + (ti*1000/REPEAT).toFixed(2) + " ms  JIT " + (tj*1000/REPEAT).toFixed(2) + " ms  speedup " + (ti/tj).toFixed(2));
}

print("Board " + process.env.BOARD + ", " + REPEAT + " calls each");
bench("emptyLoop",   "", "for (var i=0;i<1000;i++); return i;");
bench("sumLoop",     "", "var s=0; for (var i=0;i<1000;i++) s+=i; return s;");
bench("intMaths",    "", "var s=0; for (var i=0;i<500;i++) s=(s*31+i)&0xFFFF; return s;");
bench("bitOps",      "a,b", "for (var i=0;i<500;i++) a=(a<<1)^(a>>>31)^b; return a;", [1,0x1234]);
bench("whileDec",    "n", "var s=0; while (n--) s+=n; return s;", [1000]);
bench("ifElse",      "", "var s=0; for (var i=0;i<500;i++) { if (i&1) s+=i; else s-=i; } return s;");
bench("stringConcat","", "var s=''; for (var i=0;i<100;i++) s+='x'; return s.length;");
bench("arrayRead",   "", "var a=[1,2,3,4,5,6,7,8], s=0; for (var i=0;i<500;i++) s+=a[i&7]; return s;");
bench("typedArray",  "", "var a=new Uint8Array(16), s=0; for (var i=0;i<500;i++) { a[i&15]=i; s+=a[(i+1)&15]; } return s;");
// native calls with one int/float argument (Math.abs etc.) aren't JIT compiled by jsjit.c (ARM too), so use 2 args
bench("callNative",  "", "var s=0; for (var i=0;i<200;i++) s+=Math.max(i,0); return s;");
bench("callJS",      "", "var s=0; for (var i=0;i<200;i++) s+=benchHelper(i); return s;");
bench("memberAccess","", "var o={a:1,b:2}, s=0; for (var i=0;i<300;i++) s+=o.a+o.b; return s;");
if (LEDPIN!==undefined && !ONQEMU)
  bench("digitalWrite", "", "for (var i=0;i<500;i++) { digitalWrite(" + LEDPIN + ",1); digitalWrite(" + LEDPIN + ",0); } return i;");
print("Done");
