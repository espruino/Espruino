// Built-in objects should have a real prototype chain (like normal JS objects)
var r = [];

// Prototypes of built-ins keep their identity, and link back to their constructors
r.push(String.prototype === String.prototype);
r.push(String.prototype.constructor === String);
r.push("x".__proto__ === String.prototype);
r.push([].__proto__ === Array.prototype);
r.push(Object.getPrototypeOf([]) === Array.prototype);
r.push(Array.prototype.__proto__ === Object.prototype);

// Built-in classes that inherit from others (eg Uint8Array from ArrayBufferView)
r.push(Uint8Array.prototype.__proto__ === ArrayBufferView.prototype);
ArrayBufferView.prototype.myFn = function() { return this.length*2; };
r.push(new Uint8Array(3).myFn() === 6);
r.push(new Uint8Array(2) instanceof ArrayBufferView);
delete ArrayBufferView.prototype.myFn;

// Built-in instances share the prototype of their class
r.push(Serial1.__proto__ === Serial.prototype);
r.push(Serial1 instanceof Serial);

// typeof
r.push(typeof String === "function");
r.push(typeof Math === "object");

// Built-in constructors can still be called and used with `new`
r.push(String(5) === "5");
r.push(new Uint8Array([1,2]).length === 2);
r.push([] instanceof Array && [] instanceof Object);
class A extends Array {}
r.push(new A() instanceof Array);

// Adding to a built-in prototype works for instances
String.prototype.twice = function() { return this+this; };
r.push("ab".twice() === "abab");
delete String.prototype.twice;

result = r.every(x=>x===true);
if (!result) print(r);
