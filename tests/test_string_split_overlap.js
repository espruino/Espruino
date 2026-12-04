// String.split must continue searching after the end of each match
var r = [
  "aaaa".split("aa"), // ["","",""]
  "aaa".split("aa"), // ["","a"]
  "a--b---c".split("--"), // ["a","b","-c"]
  "abc".split(""), // ["a","b","c"]
  "".split(""), // []
  "".split(","), // [""]
  "a,b,".split(",") // ["a","b",""]
];
result = JSON.stringify(r) == '[["","",""],["","a"],["a","b","-c"],["a","b","c"],[],[""],["a","b",""]]';
