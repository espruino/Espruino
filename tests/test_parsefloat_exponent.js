// An 'e' with no mantissa digits isn't a number, and an 'e' with no exponent digits isn't an exponent
function same(a,b) { return (isNaN(a) && isNaN(b)) || a===b; }
var tests = [
  // [string, parseFloat result, Number result]
  ["e", NaN, NaN],
  ["E5", NaN, NaN],
  ["-e", NaN, NaN],
  [".e1", NaN, NaN],
  ["e1", NaN, NaN],
  [".", NaN, NaN],
  ["1e", 1, NaN],
  ["1e+", 1, NaN],
  ["1e-", 1, NaN],
  ["12e", 12, NaN],
  ["1e5", 100000, 100000],
  ["1e-5", 0.00001, 0.00001],
  ["1.e2", 100, 100],
  [".5e1", 5, 5],
  ["-.5e1", -5, -5],
  ["1.5e3x", 1500, NaN],
  ["1ee5", 1, NaN],
];
var fails = 0;
tests.forEach(function(t) {
  var pf = parseFloat(t[0]), n = Number(t[0]);
  if (!same(pf,t[1])) { fails++; console.log("FAIL: parseFloat("+JSON.stringify(t[0])+") = "+pf+", expected "+t[1]); }
  if (!same(n,t[2])) { fails++; console.log("FAIL: Number("+JSON.stringify(t[0])+") = "+n+", expected "+t[2]); }
});
result = fails==0;
