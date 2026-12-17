// Integer maths - jsvMathsOp has a fast path when both sides are plain integers
var one = 1, two = 2, t = true, n = null, f = 1.0, s = "1";
var tests = [
  [one===1, true], [one===two, false], [one!==two, true], [one!==1, false],
  [one==1, true], [one!=1, false],
  // mixed types must not use the integer fast path for ===
  [one===t, false], [one==t, true], [one!==t, true],
  [0===n, false], [0==n, false], [0!==n, true],
  [one===f, true], [one===s, false], [one==s, true],
  // arithmetic incl. overflow into doubles
  [3+4, 7], [3-4, -1], [6*7, 42], [1/2, 0.5], [7%3, 1], [-7%3, -1], [7%-3, 1],
  [2147483647+one, 2147483648], [-2147483648-one, -2147483649],
  [65536*65536, 4294967296],
  // bitwise and shifts
  [3&5, 1], [3|5, 7], [3^5, 6], [one<<31, -2147483648], [-8>>1, -4], [-1>>>0, 4294967295],
  // comparisons
  [one<two, true], [one<=1, true], [one>two, false], [two>=2, true],
  // null/undefined
  [n==undefined, true], [undefined==n, true], [n!=undefined, false], [n==0, false], [0==n, false],
  [n==0.5, false], [undefined==0.5, false], [n==t, false], [n<one, true], [one+undefined, NaN],
  [undefined&undefined, 0], [undefined|undefined, 0], [undefined<<undefined, 0], [undefined>>>undefined, 0],
];
var fails = tests.filter((x,i) => { if (x[0]!==x[1] && !(isNaN(x[0]) && isNaN(x[1]))) { print("Test "+i+": got "+x[0]+", expected "+x[1]); return true; } });
var sw = "none";
switch (two) { case 1: sw = "one"; break; case 2: sw = "two"; break; }

result = fails.length==0 && 5%0!=5%0 /*NaN*/ && sw=="two";
