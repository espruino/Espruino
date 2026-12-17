// JIT test - runs each body interpreted and JIT-compiled and compares the results
// Covers the features listed in README_JIT.md ("Works") and its examples.
// Paste into the Espruino console or upload with the Web IDE (QEMU or board with JIT)
E.setFlags({jitDebug:0});
print(process.env);

// globals used by the tests
var test = "Hello world";
function t() { return "Hello"; }
function sum5(a,b,c,d,e) { return a+b+c+d+e; }
function sum7(a,b,c,d,e,f,g) { return a+b+c+d+e+f+g; }
function A() { this.foo = 42; }
var o2 = { b:42, c:function() { return this.b; } };
var ua = new Uint8Array([42]);

// [name, body, params, args, thisObj]
var tests = [
  // values / literals
  ["return",      "return 1;"],
  ["true",        "return true;"],
  ["string",      "return 'Hello';"],
  ["undefined",   "var a=1;"],
  ["maths",       "return 1+2*3-4;"],
  ["chain",       "return 1+2+3+4+5;"],
  ["float",       "return 1.5*2;"],
  ["divMod",      "return [7%3, 7/2];"],
  ["bitwise",     "return [5&3, 5|3, 5^3, 1<<4, -16>>2, -16>>>28];"],
  ["compare",     "return [1<2, 2<1, 1<=1, 2>1, 1>=2, 1==1, 1!=1, 1===1, 1!==1];"],
  // unary
  ["not",         "return [!123, !0];"],
  ["bitNot",      "return ~0;"],
  ["neg",         "return -(1);"],
  ["unaryPlus",   "return +'0123';"],
  // variables / assignments
  ["global",      "return test;"],
  ["globalSet",   "i=42; return i;"],
  ["varConstLet", "var a=1; const b=2; let c=3; return a+b*c;"],
  ["postInc",     "i=0; var r=i++; return r+'/'+i;"],
  ["preInc",      "i=0; var r=++i; return r+'/'+i;"],
  ["strPlusEq",   "i='hello'; var r=(i+=' world'); return r+'/'+i;"],
  ["minusEq",     "i=3; var r=(i-=2); return r+'/'+i;"],
  ["ops",         "var a=5; a+=3; a*=2; a-=1; a<<=2; a>>=1; a|=1; return a;"],
  // control flow
  ["ifElse",      "var a=7; if (a>5) a=1; else a=2; return a;"],
  ["ifNoElse",    "var a=3; if (a>5) a=1; return a;"],
  ["ternary",     "var a=4; return a>3 ? 'big' : 'small';"],
  ["andOr",       "var a=3,b=0; return (a&&b)+'/'+(a||b)+'/'+(b||a);"],
  ["andOrConst",  "return [0&&2, 3&&2, 0||2, 3||2];"],
  ["for",         "var s=0; for (var i=0;i<10;i++) s+=i; return s;"],
  ["forNoVar",    "var s=''; for (i=0;i<5;i=i+1) s+=i; return s;"],
  ["nested",      "var s=0; for (var i=0;i<4;i++) for (var j=0;j<3;j++) s+=i*j; return s;"],
  ["while",       "var s=0,i=0; while (i<5) { s+=i*2; i++; } return s;"],
  ["whileFalse",  "while (0) {} return 1;"],
  ["whileReturn", "while (1) return 42;"],
  ["whileSkip",   "while (0) return 0; return 42;"],
  ["doWhile",     "var s=0,i=0; do { s+=i; i++; } while (i<4); return s;"],
  ["doWhileDec",  "i=5; var s=''; do { s+=i; } while (i--); return s;"],
  // member access
  ["memberDot",   "return o2.b;"],
  ["memberIdx",   "return o2['b'];"],
  ["methodThis",  "return o2.c();"],
  ["typedArray",  "var i=0; return ua[i];"],
  ["array",       "var a=[1,2,3]; return a[1]+a.length;"],
  ["object",      "var o={x:1,y:2}; return o.x+o.y;"],
  // literals / new
  ["arrayLit",    "return [1,2,1+2,'Hello','World'];"],
  ["objectLit",   "return {a:42,b:10,12:5};"],
  ["newArray",    "return new Array(1,2,3,4);"],
  ["newUser",     "return new A();"],
  // calls
  ["callUser",    "return t()+' world';"],
  ["call0",       "return Math.random()<2;"],
  ["call3",       "return Math.max(3, 9, 4) + Math.min(5, 2);"],
  ["callNested",  "return Math.max(Math.min(5,9), 3);"],
  ["call5",       "return sum5(1,2,3,4,5);"],
  ["call7",       "return sum7(1,2,3,4,5,6,7);"],
  // function arguments / this
  ["args",        "return a+'Hello world'+b;", "a,b", [1,2]],
  ["ternaryArg1", "return a?5:10;", "a", [1]],
  ["ternaryArg0", "return a?5:10;", "a", [0]],
  ["whileArgDec", "var s=''; while (i--) s+=i; return s;", "i", [5]],
  ["this",        "return this.a;", "", [], {a:42}]
];

var pass = 0, fail = 0, notJit = 0;
tests.forEach(function(tst) {
  var name = tst[0], body = tst[1], params = tst[2]||"", args = tst[3]||[], thisObj = tst[4];
  var fNormal = eval("(function("+params+"){" + body + "})");
  var fJit    = eval("(function("+params+"){'jit';" + body + "})");
  var isJit = fJit.toString().indexOf("[JIT]")>=0;
  var exp, got;
  try { exp = JSON.stringify(fNormal.apply(thisObj, args)); } catch (e) { exp = "EXC " + e; }
  try { got = JSON.stringify(fJit.apply(thisObj, args));    } catch (e) { got = "EXC " + e; }
  var ok = (exp === got);
  if (!isJit) { notJit++; ok = false; }
  if (ok) pass++; else fail++;
  print((ok ? "PASS " : "FAIL ") + name + (isJit?"":" (not JIT compiled)") + "  expected=" + exp + "  got=" + got);
});
print("Passed " + pass + ", failed " + fail + " (" + notJit + " not JIT compiled)");
