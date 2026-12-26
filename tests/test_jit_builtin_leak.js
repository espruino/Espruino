// JIT: compiling code that uses a built-in object (eg Math.max) must not add another 'Math' to root every time
function f(a, b) { return Math.max(a, b) + Math.min(a, b) + Math.cos(0); }
function jit() { return eval("("+f.toString().replace("{", "{\"jit\";")+")"); }
jit();
var m = process.memory().usage;
for (var i=0;i<10;i++) jit();
var used = process.memory().usage - m;
// a member added to the built-in object must still be found by JIT code
Math.twice = function(x) { return x*2; };
var g = eval("(function(x){\"jit\";return Math.twice(x)+Math.max(x,1);})");
var r = g(3);
if (used > 4) print("FAIL memory "+used+" blocks kept after 10 compiles");
if (r !== 9) print("FAIL Math.twice "+r);
delete Math.twice;
result = used <= 4 && r === 9;
