// E.defrag() mustn't move the block of source code the lexer is currently reading.
// Only the first block of the code string is locked, so the code needs to span
// several blocks *and* there must be free space lower in memory for defrag to move them into.
var a = [];
for (var i=0;i<300;i++) a.push("x"+i); // allocate lots of vars...
// ...so this code string ends up high in memory. Build it by appending so it's
// a normal multi-block string, not a flat string (which is one locked var and can't move)
var code = "";
["a=undefined;", "var topLevel='start';", "E.defrag();", "topLevel='after defrag';", "topLevel"].forEach(s => code += s);
var r = eval(code); // 'a' freed inside eval leaves a gap for defrag to move into
result = r=="after defrag";
