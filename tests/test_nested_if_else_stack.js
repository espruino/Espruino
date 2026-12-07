// Deeply nested 'if...else' statements used to overflow the C stack (SIGSEGV)
// because the statement parser had no stack check. They now stop with the
// interpreter's normal "Too much recursion" error instead - that error can't
// be caught in JS, so 'result' has to be set before the deep parse.

// 20,000 levels still parse and run
var n = 20000;
var ran = false;
eval(new Array(n+1).join("if(0){}else{") + "ran=true" + new Array(n+1).join("}"));
result = ran;

// 60,000 levels used to hard-crash the interpreter here
eval(new Array(60001).join("if(0){}else{") + new Array(60001).join("}"));
