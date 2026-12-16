// Test: charAt()/str[i] on a plain (byte-based) string must not
// re-encode high bytes (>= 0x80) as UTF-8.

var S = '\xe0\xe2\xfb\xec\xe0';

// 1. extract via charAt() and via str[i];
//    re-join with the two clean parts of the original string.
//    The result must reproduce the original bytes exactly.
var c1 = S.charAt(2);
var c2 = S[2];
var r1 = [S.substring(0, 2), c1, S.substring(3)].join('');
var r2 = [S.substring(0, 2), c2, S.substring(3)].join('');

result = (r1.length === S.length) && (r2.length === S.length);
for (var i = 0; i < S.length && result; i++) {
    result = (r1.charCodeAt(i) === S.charCodeAt(i));
    result = result && (r2.charCodeAt(i) === S.charCodeAt(i));
}

// 2. the same possible defect via substring() on a string that became a UTF-8
//    string at runtime: concatenating the extracted character with itself.
var t = c1 + c1; // two characters
result = result && (t.length === 2);
result = result && (t.substring(0, 2).length === 2);
result = result && (t.substring(1, 2).charCodeAt(0) === S.charCodeAt(2));
