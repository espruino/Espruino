// A class that is parsed but not executed (eg `0 && class {}`) shouldn't assert or leak memory
var r = [];
var a = 0 && class { static foo() { return 1; } };
r.push(a===0);
var b = true ? 2 : class extends Array { static bar() {} x() {} };
r.push(b===2);
var c = false ? class { constructor(x) { this.x = x; } get y() { return 1; } set y(v) {} z = 5; static w = 6; } : 3;
r.push(c===3);
class C { static baz() { return 3; } }
r.push(C.baz()===3);
result = r.every(x=>x===true);
