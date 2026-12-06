// JIT tests that need a real ESP32 board (not QEMU)
// - native heap / IRAM: the code is copied to IRAM on every call and must be freed again
// - GPIO: digitalWrite/digitalRead/setWatch from JIT code
// - JIT code running while Wifi is busy (IRAM shared with the Wifi driver)
// Build with a normal ESP32 board file plus 'JIT' in its libraries (needs the ESP32 object).
//
// Wire PIN_OUT to PIN_IN for the GPIO tests (any two free GPIOs). Set PIN_OUT=undefined to skip them.
var PIN_OUT = D25;
var PIN_IN  = D26;
E.setFlags({jitDebug:0});
print(process.env);

if (process.env.BOARD.indexOf("QEMU")>=0) throw new Error("jit_board.js is for real boards - use jit_compare.js/jit_edge.js in QEMU");
if (typeof ESP32==="undefined") throw new Error("no ESP32 object in this build");

var pass = 0, fail = 0;
function report(name, ok, info) {
  if (ok) pass++; else fail++;
  print((ok ? "PASS " : "FAIL ") + name + (info ? "  " + info : ""));
}
function heap() { return ESP32.getState().freeHeap; }
function jit(params, body) { return eval("(function("+params+"){'jit';" + body + "})"); }

print("Board " + process.env.BOARD + ", " + process.env.VERSION);
print("State " + JSON.stringify(ESP32.getState()));

// ---------------------------------------------------- native heap / IRAM
(function() {
  var f = jit("a", "var s=0; for (var i=0;i<10;i++) s+=a*i; return s;");
  report("compiled", f.toString().indexOf("[JIT]")>=0);
  f(1);
  var h0 = heap();
  for (var i=0;i<1000;i++) f(i);
  var h1 = heap();
  report("heapStable1000calls", Math.abs(h0-h1)<256, "freeHeap " + h0 + " -> " + h1);
  // big function -> big IRAM block per call
  var body = "var s=0;"; for (i=0;i<300;i++) body += "s+=" + (100000+i) + ";";
  var g = jit("", body + "return s;");
  var r = g();
  h0 = heap();
  for (i=0;i<100;i++) g();
  h1 = heap();
  report("heapStableBigFunction", Math.abs(h0-h1)<256 && r===g(), "freeHeap " + h0 + " -> " + h1 + ", result " + r);
})();

function done() { print("Passed " + pass + ", failed " + fail); }

// ---------------------------------------------------- JIT while Wifi is busy
function wifiTest() {
  var wifi;
  try { wifi = require("Wifi"); } catch (e) {}
  if (!wifi) { print("SKIP wifi (no Wifi module)"); done(); return; }
  var f = jit("a", "var s=0; for (var i=0;i<50;i++) s+=a; return s;");
  var count = 0, errors = 0, h0 = heap();
  var iv = setInterval(function() {
    for (var i=0;i<20;i++) { if (f(i)!==i*50) errors++; count++; }
  }, 5);
  wifi.scan(function(aps) {
    clearInterval(iv);
    report("jitDuringWifiScan", errors===0 && count>0, count + " calls, " + errors + " errors, " + (aps?aps.length:0) + " APs, freeHeap " + h0 + " -> " + heap());
    done();
  });
}

// ---------------------------------------------------- GPIO from JIT code
if (PIN_OUT!==undefined) {
  pinMode(PIN_IN, "input");
  var wr = jit("p,v", "digitalWrite(p,v);");
  var rd = jit("p", "return digitalRead(p);");
  wr(PIN_OUT, 1); var r1 = rd(PIN_IN);
  wr(PIN_OUT, 0); var r0 = rd(PIN_IN);
  report("gpioLoopback", r1===1 && r0===0, "read " + r1 + "/" + r0 + " (is " + PIN_OUT + " wired to " + PIN_IN + "?)");
  var toggles = 0;
  var cb = jit("e", "toggles++;");
  var w = setWatch(cb, PIN_IN, {repeat:true, edge:"both"});
  var tg = jit("p,n", "for (var i=0;i<n;i++) { digitalWrite(p,1); digitalWrite(p,0); }");
  tg(PIN_OUT, 10);
  setTimeout(function() {
    clearWatch(w);
    report("setWatchJitCallback", toggles===20, "edges " + toggles + " (expected 20)");
    wifiTest();
  }, 200);
} else wifiTest();

