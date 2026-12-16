// Test: substring()/slice()/substr() take CHARACTER indices,
// even on a UTF-8 string.

// seven characters, each 2 bytes in UTF-8 (14 backing bytes)
var s = "\u00f6\u00f1\u00fa\u00e8\u00fc\u00e4\u00f5";

result = (s.length === 7);

// substring: a character range
result = result && (s.substring(0, 3).length === 3);
result = result && (s.substring(0, 3).charCodeAt(2) === 0xfa);
result = result && (s.substring(3, 6).length === 3);
result = result && (s.substring(3, 6).charCodeAt(0) === 0xe8);

// slice: from a character index to the end
result = result && (s.slice(2).length === 5);
result = result && (s.slice(2).charCodeAt(0) === 0xfa);

// substr: start character + character count
result = result && (s.substr(2, 3).length === 3);
result = result && (s.substr(2, 3).charCodeAt(0) === 0xfa);
