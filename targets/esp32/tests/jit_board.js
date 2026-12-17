// JIT tests that need a real ESP32 board (not QEMU)
// - native heap: JIT code must not leak heap (copy fallback) and must run in place
// - GPIO: digitalWrite/digitalRead/setWatch from JIT code
// - JIT code running while Wifi is busy
// Build with a normal ESP32 board file plus 'JIT' (or USE_JIT=1), needs the ESP32 object.
// The tests run from a timer after the upload has finished - running them during the upload
// blocks the console and the Web IDE gives up with 'Prompt not detected'.
//
// Wire PIN_OUT to PIN_IN for the GPIO tests (any two free GPIOs). Set PIN_OUT=undefined to skip them.
// ESP32: D25/D26, ESP32-S3: D43/D44 (UART0 TX/RX - free with the console on USB), ESP32-C3: D4/D5
var B = process.env.BOARD;
var PIN_OUT = (B=="ESP32") ? D25 : (B=="ESP32S3") ? D43 : D4;
var PIN_IN  = (B=="ESP32") ? D26 : (B=="ESP32S3") ? D44 : D5;
E.setFlags({jitDebug:0});
print(process.env);

if (process.env.BOARD.indexOf("QEMU")>=0) throw new Error("jit_board.js is for real boards - use jit_compare.js/jit_edge.js in QEMU");
if (typeof ESP32==="undefined") throw new Error("no ESP32 object in this build");

var pass = 0, fail = 0, skip = 0;
function report(name, ok, info) {
  if (ok) pass++; else fail++;
  print((ok ? "PASS " : "FAIL ") + name + (info ? "  " + info : ""));
}
function heap() { return ESP32.getState().freeHeap; }
function jit(params, body) { return eval("(function("+params+"){'jit';" + body + "})"); }
function isJit(f) { return f.toString().indexOf("[JIT]")>=0; }

// Each step is a function. A step that finishes later (timer, callback) returns true and calls next() itself
var tests = [];
function queue(f) { tests.push(f); }
function next() { setTimeout(runNext, 10); }
function runNext() {
  var t = tests.shift();
  if (!t) { print("Passed " + pass + ", failed " + fail + ", skipped " + skip); return; }
  if (!t()) next();
}

// ---------------------------------------------------- native heap
queue(function() {
  var f = jit("a", "var s=0; for (var i=0;i<10;i++) s+=a*i; return s;");
  report("compiled", isJit(f));
  f(1);
  var h0 = heap();
  for (var i=0;i<1000;i++) f(i);
  var h1 = heap();
  report("heapStable1000calls", Math.abs(h0-h1)<256, "freeHeap " + h0 + " -> " + h1);
});
// big function (70 statements, ~5KB code) - 300 statements ran out of JsVars without PSRAM
queue(function() {
  var free = process.memory().free;
  if (free < 1500) { skip++; print("SKIP heapStableBigFunction  (needs >= 1500 free JsVars, have " + free + ")"); return; }
  var body = "var s=0;"; for (var i=0;i<70;i++) body += "s+=" + (100000+i) + ";";
  var g = jit("", body + "return s;");
  if (!isJit(g)) { report("heapStableBigFunction", false, "(not JIT compiled)"); return; }
  var r = g();
  var h0 = heap();
  for (i=0;i<100;i++) g();
  var h1 = heap();
  report("heapStableBigFunction", Math.abs(h0-h1)<256 && r===7002415, "freeHeap " + h0 + " -> " + h1 + ", result " + r);
});

// ---------------------------------------------------- GPIO from JIT code
if (PIN_OUT!==undefined) {
  var wr, rd, toggles = 0; // toggles is global: the JIT callback increments it
  queue(function() {
    pinMode(PIN_OUT, "output");
    pinMode(PIN_IN, "input");
    wr = jit("p,v", "digitalWrite(p,v);");
    rd = jit("p", "return digitalRead(p);");
    // read back with the interpreter too, so a missing wire and a JIT problem can be told apart
    wr(PIN_OUT, 1); var r1 = rd(PIN_IN), i1 = digitalRead(PIN_IN);
    wr(PIN_OUT, 0); var r0 = rd(PIN_IN), i0 = digitalRead(PIN_IN);
    report("gpioLoopback", isJit(wr) && isJit(rd) && r1===1 && r0===0,
      "JIT read " + r1 + "/" + r0 + ", interpreter read " + i1 + "/" + i0 +
      (isJit(wr) && isJit(rd) ? "" : " (not JIT compiled)") +
      (i1===1 && i0===0 ? "" : " (is " + PIN_OUT + " wired to " + PIN_IN + "?)"));
  });
  queue(function() {
    toggles = 0;
    var cb = jit("e", "toggles++;");
    var w = setWatch(cb, PIN_IN, {repeat:true, edge:"both"});
    var tg = jit("p,n", "for (var i=0;i<n;i++) { digitalWrite(p,1); digitalWrite(p,0); }");
    tg(PIN_OUT, 10);
    setTimeout(function() {
      clearWatch(w);
      report("setWatchJitCallback", isJit(cb) && isJit(tg) && toggles===20, "edges " + toggles + " (expected 20)");
      next();
    }, 200);
    return true;
  });
} else { skip += 2; print("SKIP gpio (PIN_OUT undefined)"); }

// ---------------------------------------------------- JIT while Wifi is busy
queue(function() {
  var wifi;
  try { wifi = require("Wifi"); } catch (e) {}
  if (!wifi) { skip++; print("SKIP wifi (no Wifi module)"); return; }
  var f = jit("a", "var s=0; for (var i=0;i<50;i++) s+=a; return s;");
  var count = 0, errors = 0, h0 = heap();
  var iv = setInterval(function() {
    for (var i=0;i<20;i++) { if (f(i)!==i*50) errors++; count++; }
  }, 5);
  wifi.scan(function(aps) {
    clearInterval(iv);
    report("jitDuringWifiScan", isJit(f) && errors===0 && count>0, count + " calls, " + errors + " errors, " + (aps?aps.length:0) + " APs, freeHeap " + h0 + " -> " + heap());
    next();
  });
  return true;
});

setTimeout(function() {
  print("Board " + process.env.BOARD + ", " + process.env.VERSION + ", " + tests.length + " steps");
  print("State " + JSON.stringify(ESP32.getState()));
  runNext();
}, 500);
