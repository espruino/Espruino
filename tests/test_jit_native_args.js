// JIT: direct calls to built-in functions with one argument, eg. Math.cos(x)
// Before the fix: int/float args weren't JIT compiled ("Unknown arg typoe"), the argument of
// Object.keys(o) was clobbered by unlocking 'Math'/'Object', and JsVar args were never unlocked
var hasJIT = (function(){"jit";return 1;}).toString().indexOf("[JIT]")>=0;
var fails = 0;
function test(body, x) {
  var j = eval("(function(x){\"jit\";return "+body+";})");
  var i = eval("(function(x){return "+body+";})");
  var a = j(x), b = i(x);
  if ((hasJIT && j.toString().indexOf("[JIT]")<0) || JSON.stringify(a)!==JSON.stringify(b)) {
    fails++;
    print("FAIL "+body+" "+(j.toString().indexOf("[JIT]")<0?"not JIT ":"")+JSON.stringify(a)+" != "+JSON.stringify(b));
  }
}
test("Math.cos(x)", 0.5);
test("Math.sqrt(x)", 7);
test("Math.floor(x)", 2.7);
test("Math.floor(x)", "3.7");
test("Math.round(x)", 7);
test("Math.abs(x)", -0.5);
test("Math.sqrt()", 0);
test("E.reverseByte(x)", 3);
test("Object.keys(x).length", {a:1,b:2,c:3});
test("Math.sin(Math.cos(x))", 0.5);
// a JsVar argument must be unlocked after the call
var f = eval("(function(){\"jit\";return Object.keys({a:1,b:2}).length;})");
f();
var m = process.memory().usage;
for (var n=0;n<50;n++) f();
if (process.memory().usage > m+4) { fails++; print("FAIL memory "+(process.memory().usage-m)); }
result = fails==0;
