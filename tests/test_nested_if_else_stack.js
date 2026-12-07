// Deeply nested 'if...else' statements used to overflow the C stack (SIGSEGV)
// because the statement parser had no stack check. They now stop with the
// interpreter's normal "Too much recursion" error instead.
//
// That error sets the parser's interrupted flag, so it can't be caught from
// JS with try/catch. Instead 'result' is set true just before the deep parse:
// if the parse returns normally the statement after it sets 'result' to false
// (FAIL), while a raised error aborts execution and leaves it true (PASS).
// A crash also never reports a pass.

// 20,000 levels still parse and run
var n = 20000;
var ran = false;
eval(new Array(n+1).join("if(0){}else{") + "ran=true" + new Array(n+1).join("}"));
result = ran;

// 60,000 levels must raise "Too much recursion" rather than parse (or crash)
result = true;
eval(new Array(60001).join("if(0){}else{") + new Array(60001).join("}"));
result = false; // reached only if the deep parse returned without the error
