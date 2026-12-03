// Math.atan/atan2 - particularly for builds with SAVE_ON_FLASH_MATH (eg Pixl.js) which use our own atan
function near(a,b) { return (isNaN(a) && isNaN(b)) || Math.abs(a-b) < 1e-10; }
var tests = [
  [Math.atan(1), Math.PI/4],
  [Math.atan(-1), -Math.PI/4],
  [Math.atan(0.99), 0.7803730800666359],
  [Math.atan(1.01), 0.7903732467283024],
  [Math.atan(0.5), 0.4636476090008061],
  [Math.atan(2), 1.1071487177940904],
  [Math.atan(Infinity), Math.PI/2],
  [Math.atan2(1,1), Math.PI/4],
  [Math.atan2(1,-1), 3*Math.PI/4],
  [Math.atan2(-1,-1), -3*Math.PI/4],
  [Math.atan2(1,0), Math.PI/2],
  [Math.atan2(0,-1), Math.PI],
  [Math.atan2(0,0), 0],
  [Math.atan2(1,NaN), NaN],
  [Math.atan2(NaN,1), NaN],
];
var fails = 0;
tests.forEach(function(t,i) {
  if (!near(t[0],t[1])) { fails++; console.log("FAIL: test "+i+" got "+t[0]+", expected "+t[1]); }
});
result = fails==0;
