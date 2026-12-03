// Exponent form should always have a mantissa normalised to [1,10) - eg "1e+21" not "10e+20"
var tests = [
  [1e21, "1e+21"],
  [-1e21, "-1e+21"],
  [1e22, "1e+22"],
  [1e25, "1e+25"],
  [1.5e21, "1.5e+21"],
  [9.99e21, "9.99e+21"],
  [1.23e27, "1.23e+27"],
  [1e300, "1e+300"],
  [1e20, "100000000000000000000"],
  [1e-7, "1e-7"],
  [1.5e-7, "1.5e-7"],
  [1e-6, "0.000001"],
];
var fails = 0;
tests.forEach(function(t) {
  var s = ""+t[0];
  if (s!=t[1]) { fails++; console.log("FAIL: expected "+JSON.stringify(t[1])+", got "+JSON.stringify(s)); }
});
result = fails==0;
