/*
 * This file is part of Espruino, a JavaScript interpreter for Microcontrollers
 *
 * Copyright (C) 2013 Gordon Williams <gw@pur3.co.uk>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * This file is designed to be parsed during the build process
 *
 * Contains JavaScript HTTP Functions
 * ----------------------------------------------------------------------------
 */
#include "jswrap_net.h"
#include "jswrap_http.h"
#include "jsvariterator.h"
#include "socketserver.h"

#include "../network.h"

/*JSON{
  "type" : "library",
  "class" : "http"
}
This library allows you to create http servers and make http requests

In order to use this, you will need an extra module to get network connectivity
such as the [TI CC3000](/CC3000) or [WIZnet W5500](/WIZnet).

This is designed to be a cut-down version of the [node.js
library](http://nodejs.org/api/http.html). Please see the [Internet](/Internet)
page for more information on how to use it.
*/

/*JSON{
  "type" : "class",
  "library" : "http",
  "class" : "httpSrv"
}
The HTTP server created by `require('http').createServer`
*/
// there is a 'connect' event on httpSrv, but it's used by createServer and isn't node-compliant

/*JSON{
  "type" : "class",
  "library" : "http",
  "class" : "httpSRq"
}
The HTTP server request
*/
/*JSON{
  "type" : "event",
  "class" : "httpSRq",
  "name" : "data",
  "params" : [
    ["data","JsVar","A string containing one or more characters of received data"]
  ]
}
The 'data' event is called when data is received. If a handler is defined with
`X.on('data', function(data) { ... })` then it will be called, otherwise data
will be stored in an internal buffer, where it can be retrieved with `X.read()`

```
require("http").createServer(function (req, res) {
  var body = "";
  req.on("data", function(data) { body += data; });
  req.on("end", function() {
    print("Received", body); // eg. the contents of a POST request
    res.end("Got "+body.length+" bytes");
  });
}).listen(80);
```
*/
/*JSON{
  "type" : "event",
  "class" : "httpSRq",
  "name" : "close"
}
Called when the connection closes.

```
require("http").createServer(function (req, res) {
  req.on("close", function() { print("Request finished"); });
  res.end("OK");
}).listen(80);
```
*/


/*JSON{
    "type" : "property",
    "class" : "httpSRq",
    "name" : "headers",
    "generate" : false,
    "return" : ["JsVar", "An object mapping header name to value" ]
}
The headers to sent to the server with this HTTP request.

```
require("http").createServer(function (req, res) {
  print(req.headers["User-Agent"]); // eg. "Mozilla/5.0 ..."
  res.end("OK");
}).listen(80);
```
*//*Documentation only*/
/*JSON{
    "type" : "property",
    "class" : "httpSRq",
    "name" : "method",
    "generate" : false,
    "return" : ["JsVar", "A string" ]
}
The HTTP method used with this request. Often `"GET"`.

```
require("http").createServer(function (req, res) {
  if (req.method == "POST") {
    // read the request body with req.on("data", ...)
  }
  res.end("You sent a "+req.method+" request"); // eg. "GET"
}).listen(80);
```
*//*Documentation only*/
/*JSON{
    "type" : "property",
    "class" : "httpSRq",
    "name" : "url",
    "generate" : false,
    "return" : ["JsVar", "A string representing the URL" ]
}
The URL requested in this HTTP request, for instance:

* `"/"` - the main page
* `"/favicon.ico"` - the web page's icon

```
require("http").createServer(function (req, res) {
  // for a request to http://<device ip>/led?on=1, req.url is "/led?on=1"
  var u = url.parse(req.url, true);
  if (u.pathname == "/led") {
    print("LED", u.query.on); // prints "LED 1"
    res.end("OK");
  } else {
    res.writeHead(404);
    res.end("Not found");
  }
}).listen(80);
```
*//*Documentation only*/

/*JSON{
  "type" : "method",
  "class" : "httpSRq",
  "name" : "available",
  "generate" : "jswrap_stream_available",
  "return" : ["int","How many bytes are available"]
}
Return how many bytes are available to read. If there is already a listener for
data, this will always return 0.

```
// without a 'data' handler, data from the request is buffered
require("http").createServer(function (req, res) {
  setTimeout(function() {
    print(req.available(), "bytes:", req.read());
    res.end("OK");
  }, 100);
}).listen(80);
```
*/
/*JSON{
  "type" : "method",
  "class" : "httpSRq",
  "name" : "read",
  "generate" : "jswrap_stream_read",
  "params" : [
    ["chars","int","The number of characters to read, or undefined/0 for all available"]
  ],
  "return" : ["JsVar","A string containing the required bytes."]
}
Return a string containing characters that have been received

```
// without a 'data' handler, data from the request is buffered
require("http").createServer(function (req, res) {
  setTimeout(function() {
    var body = req.read(); // read all the data received so far
    res.end("Got "+body.length+" bytes");
  }, 100);
}).listen(80);
```
*/
/*JSON{
  "type" : "method",
  "class" : "httpSRq",
  "name" : "pipe",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_pipe",
  "params" : [
    ["destination","JsVar","The destination file/stream that will receive content from the source."],
    ["options","JsVar",["[optional] An object `{ chunkSize : int=32, end : bool=true, complete : function }`","chunkSize : The amount of data to pipe from source to destination at a time","complete : a function to call when the pipe activity is complete","end : call the 'end' function on the destination when the source is finished"]]
  ],
  "typescript": "pipe(dest: any, options?: PipeOptions): void"
}
Pipe this to a stream (an object with a 'write' method)

```
// save the body of a POST request to a file
require("http").createServer(function (req, res) {
  req.pipe(E.openFile("upload.txt", "w"), {
    complete : function() { res.end("Saved!"); }
  });
}).listen(80);
```
*/

/*JSON{
  "type" : "class",
  "library" : "http",
  "class" : "httpSRs"
}
The HTTP server response
*/
/*JSON{
  "type" : "event",
  "class" : "httpSRs",
  "name" : "drain"
}
An event that is fired when the buffer is empty and it can accept more data to
send.

```
// stream a large response a line at a time, without using much RAM
require("http").createServer(function (req, res) {
  var line = 0;
  res.writeHead(200, {"Content-Type": "text/plain"});
  res.on("drain", function() { // called when we can send more data
    if (line < 1000) res.write("Line "+(line++)+"\n");
    else res.end();
  });
}).listen(80);
```
*/
/*JSON{
  "type" : "event",
  "class" : "httpSRs",
  "name" : "close"
}
Called when the connection closes.

```
require("http").createServer(function (req, res) {
  res.on("close", function() { print("Response sent"); });
  res.end("Hello World");
}).listen(80);
```
*/

/*JSON{
  "type" : "class",
  "library" : "http",
  "class" : "httpCRq"
}
The HTTP client request, returned by `http.request()` and `http.get()`.
*/
/*JSON{
  "type" : "event",
  "class" : "httpCRq",
  "name" : "drain"
}
An event that is fired when the buffer is empty and it can accept more data to
send.

```
// stream a large POST request without using much RAM
var line = 0;
var req = require("http").request({host:"192.168.1.10", path:"/upload", method:"POST"}, function(res) {
  print("Status", res.statusCode);
});
req.on("drain", function() { // called when we can send more data
  if (line < 100) req.write("Line "+(line++)+"\n");
  else req.end();
});
```
*/
/*JSON{
  "type" : "event",
  "class" : "httpCRq",
  "name" : "error"
}
An event that is fired if there is an error making the request and the response
callback has not been invoked. In this case the error event concludes the
request attempt. The error event function receives an error object as parameter
with a `code` field and a `message` field.

```
var req = require("http").get("http://192.168.1.123/", function(res) {
  res.on("data", function(d) { print(d); });
});
req.on("error", function(e) {
  print("Error:", e.message); // eg. if the host can't be reached
});
```
*/

/*JSON{
  "type" : "class",
  "library" : "http",
  "class" : "httpCRs"
}
The HTTP client response, passed to the callback of `http.request()` an
`http.get()`.
*/
/*JSON{
  "type" : "event",
  "class" : "httpCRs",
  "name" : "data",
  "params" : [
    ["data","JsVar","A string containing one or more characters of received data"]
  ]
}
The 'data' event is called when data is received. If a handler is defined with
`X.on('data', function(data) { ... })` then it will be called, otherwise data
will be stored in an internal buffer, where it can be retrieved with `X.read()`

```
require("http").get("http://www.espruino.com/", function(res) {
  var contents = "";
  res.on("data", function(data) { contents += data; });
  res.on("close", function() { print("Got", contents.length, "bytes"); });
});
```
*/
/*JSON{
  "type" : "event",
  "class" : "httpCRs",
  "name" : "close"
}
Called when the connection closes with one `hadError` boolean parameter, which
indicates whether an error occurred.

```
require("http").get("http://www.espruino.com/", function(res) {
  var contents = "";
  res.on("data", function(data) { contents += data; });
  res.on("close", function(hadError) {
    if (!hadError) print("Got", contents.length, "bytes");
  });
});
```
*/
/*JSON{
  "type" : "event",
  "class" : "httpCRs",
  "name" : "error"
}
An event that is fired if there is an error receiving the response. The error
event function receives an error object as parameter with a `code` field and a
`message` field. After the error event the close even will also be triggered to
conclude the HTTP request/response.

```
require("http").get("http://www.espruino.com/", function(res) {
  res.on("error", function(e) {
    print("Error receiving data:", e.message);
  });
});
```
*/
/*JSON{
    "type" : "property",
    "class" : "httpCRs",
    "name" : "headers",
    "generate" : false,
    "return" : ["JsVar", "An object mapping header name to value" ]
}
The headers received along with the HTTP response

```
require("http").get("http://www.espruino.com/", function(res) {
  print(res.headers["Content-Type"]); // eg. "text/html"
});
```
*//*Documentation only*/
/*JSON{
    "type" : "property",
    "class" : "httpCRs",
    "name" : "statusCode",
    "generate" : false,
    "return" : ["JsVar", "The status code as a String" ]
}
The HTTP response's status code - usually `"200"` if all went well

```
require("http").get("http://www.espruino.com/does-not-exist", function(res) {
  print(res.statusCode); // prints "404"
});
```
*//*Documentation only*/
/*JSON{
    "type" : "property",
    "class" : "httpCRs",
    "name" : "statusMessage",
    "generate" : false,
    "return" : ["JsVar", "An String Status Message" ]
}
The HTTP response's status message - Usually `"OK"` if all went well

```
require("http").get("http://www.espruino.com/", function(res) {
  print(res.statusCode, res.statusMessage); // eg. "200 OK"
});
```
*//*Documentation only*/
/*JSON{
    "type" : "property",
    "class" : "httpCRs",
    "name" : "httpVersion",
    "generate" : false,
    "return" : ["JsVar", "Th" ]
}
The HTTP version reported back by the server - usually `"1.1"`

```
require("http").get("http://www.espruino.com/", function(res) {
  print("HTTP version", res.httpVersion); // eg. "1.1"
});
```
*//*Documentation only*/
/*JSON{
  "type" : "method",
  "class" : "httpCRs",
  "name" : "available",
  "generate" : "jswrap_stream_available",
  "return" : ["int","How many bytes are available"]
}
Return how many bytes are available to read. If there is a 'data' event handler,
this will always return 0.

```
// without a 'data' handler, data from the response is buffered
require("http").get("http://www.espruino.com/", function(res) {
  setTimeout(function() {
    print(res.available(), "bytes:", res.read());
  }, 500);
});
```
*/
/*JSON{
  "type" : "method",
  "class" : "httpCRs",
  "name" : "read",
  "generate" : "jswrap_stream_read",
  "params" : [
    ["chars","int","The number of characters to read, or undefined/0 for all available"]
  ],
  "return" : ["JsVar","A string containing the required bytes."]
}
Return a string containing characters that have been received

```
// without a 'data' handler, data from the response is buffered
require("http").get("http://www.espruino.com/", function(res) {
  res.on("close", function() {
    print("Got", res.read());
  });
});
```
*/
/*JSON{
  "type" : "method",
  "class" : "httpCRs",
  "name" : "pipe",
  "ifndef" : "SAVE_ON_FLASH",
  "generate" : "jswrap_pipe",
  "params" : [
    ["destination","JsVar","The destination file/stream that will receive content from the source."],
    ["options","JsVar",["[optional] An object `{ chunkSize : int=32, end : bool=true, complete : function }`","chunkSize : The amount of data to pipe from source to destination at a time","complete : a function to call when the pipe activity is complete","end : call the 'end' function on the destination when the source is finished"]]
  ],
  "typescript": "pipe(destination: any, options?: PipeOptions): void"
}
Pipe this to a stream (an object with a 'write' method)

```
// download a web page straight to a file
require("http").get("http://www.espruino.com/", function(res) {
  res.pipe(E.openFile("page.html", "w"));
});
```
*/






// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
/*JSON{
  "type" : "staticmethod",
  "class" : "http",
  "name" : "createServer",
  "generate" : "jswrap_http_createServer",
  "params" : [
    ["callback","JsVar","A function(request,response) that will be called when a connection is made"]
  ],
  "return" : ["JsVar","Returns a new httpSrv object"],
  "return_object" : "httpSrv"
}
Create an HTTP Server

When a request to the server is made, the callback is called. In the callback
you can use the methods on the response (`httpSRs`) to send data. You can also
add `request.on('data',function() { ... })` to listen for POSTed data

```
require("http").createServer(function (req, res) {
  res.writeHead(200, {"Content-Type": "text/plain"});
  res.end("Hello World");
}).listen(8080);
// visiting http://<device ip>:8080 shows "Hello World"
```
*/

JsVar *jswrap_http_createServer(JsVar *callback) {
  JsVar *skippedCallback = jsvSkipName(callback);
  if (!jsvIsFunction(skippedCallback)) {
    jsExceptionExpecting(JSET_TYPEERROR, "Function", skippedCallback);
    jsvUnLock(skippedCallback);
    return 0;
  }
  jsvUnLock(skippedCallback);
  return serverNew(ST_HTTP, callback);
}

/*JSON{
  "type" : "staticmethod",
  "class" : "http",
  "name" : "request",
    "generate_full" : "jswrap_net_connect(options, callback, ST_HTTP)",
  "params" : [
    ["options","JsVar","An object containing host,port,path,method,headers fields (and also ca,key,cert if HTTPS is enabled)"],
    ["callback","JsVar","A function(res) that will be called when a connection is made. You can then call `res.on('data', function(data) { ... })` and `res.on('close', function() { ... })` to deal with the response."]
  ],
  "return" : ["JsVar","Returns a new httpCRq object"],
  "return_object" : "httpCRq"
}
Create an HTTP Request - `end()` must be called on it to complete the operation.
`options` is of the form:

```
var options = {
    host: 'example.com', // host name
    port: 80,            // (optional) port, defaults to 80
    path: '/',           // path sent to server
    method: 'GET',       // HTTP command sent to server (must be uppercase 'GET', 'POST', etc)
    protocol: 'http:',   // optional protocol - https: or http:
    headers: { key : value, key : value } // (optional) HTTP headers
  };
var req = require("http").request(options, function(res) {
  res.on('data', function(data) {
    console.log("HTTP> "+data);
  });
  res.on('close', function(data) {
    console.log("Connection closed");
  });
});
// You can req.write(...) here if your request requires data to be sent.
req.end(); // called to finish the HTTP request and get the response
```

You can easily pre-populate `options` from a URL using `var options =
url.parse("http://www.example.com/foo.html")`

There's an example of using [`http.request` for HTTP POST
here](/Internet#http-post)

**Note:** if TLS/HTTPS is enabled, options can have `ca`, `key` and `cert`
fields. See `tls.connect` for more information about these and how to use them.

*/

/*JSON{
  "type" : "staticmethod",
  "class" : "http",
  "name" : "get",
  "generate" : "jswrap_http_get",
  "params" : [
    ["options","JsVar","A simple URL, or an object containing host,port,path,method fields"],
    ["callback","JsVar","A function(res) that will be called when a connection is made. You can then call `res.on('data', function(data) { ... })` and `res.on('close', function() { ... })` to deal with the response."]
  ],
  "return" : ["JsVar","Returns a new httpCRq object"],
  "return_object" : "httpCRq"
}
Request a webpage over HTTP - a convenience function for `http.request()` that
makes sure the HTTP command is 'GET', and that calls `end` automatically.

```
require("http").get("http://pur3.co.uk/hello.txt", function(res) {
  res.on('data', function(data) {
    console.log("HTTP> "+data);
  });
  res.on('close', function(data) {
    console.log("Connection closed");
  });
});
```

See `http.request()` and [the Internet page](/Internet) for more usage examples.
*/
JsVar *jswrap_http_get(JsVar *options, JsVar *callback) {
  JsNetwork net;
  if (!networkGetFromVarIfOnline(&net)) return 0;

  if (jsvIsObject(options)) {
    // if options is a string - it will be parsed, and GET will be set automatically
    jsvObjectSetStringChild(options, "method", "GET");
  }
  JsVar *skippedCallback = jsvSkipName(callback);
  if (!jsvIsUndefined(skippedCallback) && !jsvIsFunction(skippedCallback)) {
    jsExceptionExpecting(JSET_TYPEERROR, "Function", skippedCallback);
    jsvUnLock(skippedCallback);
    return 0;
  }
  jsvUnLock(skippedCallback);
  JsVar *cliReq = jswrap_net_connect(options, callback, ST_HTTP);
  if (cliReq) clientRequestEnd(&net, cliReq);
  networkFree(&net);
  return cliReq;
}

// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
/*JSON{
  "type" : "method",
  "class" : "httpSrv",
  "name" : "listen",
  "generate_full" : "jswrap_net_server_listen(parent, port, ST_HTTP)",
  "params" : [
    ["port","int32","The port to listen on"]
  ],
  "return" : ["JsVar","The HTTP server instance that 'listen' was called on"]
}
Start listening for new HTTP connections on the given port

```
var server = require("http").createServer(function (req, res) {
  res.end("Hello World");
});
server.listen(8080); // start listening on port 8080
```
*/
// Re-use existing

/*JSON{
  "type" : "method",
  "class" : "httpSrv",
  "name" : "close",
  "generate" : "jswrap_net_server_close"
}
Stop listening for new HTTP connections

```
var server = require("http").createServer(function (req, res) {
  res.end("Hello World");
});
server.listen(8080);
// later...
server.close(); // stop accepting new connections
```
*/
// Re-use existing


// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
/*JSON{
    "type" : "property",
    "class" : "httpSRs",
    "name" : "headers",
    "generate" : false,
    "return" : ["JsVar", "An object mapping header name to value" ]
}
The headers to send back along with the HTTP response.

The default contents are:

```
{
  "Connection": "close"
 }
```
*//*Documentation only*/

/*JSON{
  "type" : "method",
  "class" : "httpSRs",
  "name" : "write",
  "generate" : "jswrap_httpSRs_write",
  "params" : [
    ["data","JsVar","A string containing data to send"]
  ],
  "return" : ["bool","For node.js compatibility, returns the boolean false. When the send buffer is empty, a `drain` event will be sent"]
}
This function writes the `data` argument as a string. Data that is passed in
(including arrays) will be converted to a string with the normal JavaScript
`toString` method. For more information about sending binary data see
`Socket.write`

```
require("http").createServer(function (req, res) {
  res.writeHead(200, {"Content-Type": "text/html"});
  res.write("<html><body>");
  res.write("<h1>Temperature is "+E.getTemperature()+"</h1>");
  res.end("</body></html>");
}).listen(80);
```
*/
bool jswrap_httpSRs_write(JsVar *parent, JsVar *data) {
  serverResponseWrite(parent, data);
  return false;
}

/*JSON{
  "type" : "method",
  "class" : "httpSRs",
  "name" : "end",
  "generate" : "jswrap_httpSRs_end",
  "params" : [
    ["data","JsVar","A string containing data to send"]
  ]
}
See `Socket.write` for more information about the data argument

```
require("http").createServer(function (req, res) {
  res.writeHead(200);
  res.end("Hello World"); // send the data, then close the connection
}).listen(80);
```
*/
void jswrap_httpSRs_end(JsVar *parent, JsVar *data) {
  if (!jsvIsUndefined(data)) jswrap_httpSRs_write(parent, data);
  serverResponseEnd(parent);
}


/*JSON{
  "type" : "method",
  "class" : "httpSRs",
  "name" : "writeHead",
  "generate" : "jswrap_httpSRs_writeHead",
  "params" : [
    ["statusCode","int32","The HTTP status code"],
    ["headers","JsVar","An object containing the headers"]
  ]
}
Send the given status code and headers. If not explicitly called this will be
done automatically the first time data is written to the response.

This cannot be called twice, or after data has already been sent in the
response.

```
require("http").createServer(function (req, res) {
  if (req.url == "/") {
    res.writeHead(200, {"Content-Type": "text/html"});
    res.end("<h1>Hello</h1>");
  } else {
    res.writeHead(404, {"Content-Type": "text/plain"});
    res.end("Not found");
  }
}).listen(80);
```
*/
void jswrap_httpSRs_writeHead(JsVar *parent, int statusCode, JsVar *headers) {
  serverResponseWriteHead(parent, statusCode, headers);
}

/*JSON{
  "type" : "method",
  "class" : "httpSRs",
  "name" : "setHeader",
  "generate" : "jswrap_httpSRs_setHeader",
  "params" : [
    ["name","JsVar","The name of the header as a String"],
    ["value","JsVar","The value of the header as a String"]
  ]
}
Set a value to send in the header of this HTTP response. This updates the
`httpSRs.headers` property.

Any headers supplied to `writeHead` will overwrite any headers with the same
name.

```
require("http").createServer(function (req, res) {
  res.setHeader("Content-Type", "application/json");
  res.setHeader("Access-Control-Allow-Origin", "*");
  res.end(JSON.stringify({temperature:E.getTemperature()}));
}).listen(80);
```
*/
void jswrap_httpSRs_setHeader(JsVar *parent, JsVar *name, JsVar *value) {
  serverResponseSetHeader(parent, name, value);
}

// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------
/*JSON{
  "type" : "method",
  "class" : "httpCRq",
  "name" : "write",
  "generate" : "jswrap_net_socket_write",
  "params" : [
    ["data","JsVar","A string containing data to send"]
  ],
  "return" : ["bool","For node.js compatibility, returns the boolean false. When the send buffer is empty, a `drain` event will be sent"]
}
This function writes the `data` argument as a string. Data that is passed in
(including arrays) will be converted to a string with the normal JavaScript
`toString` method. For more information about sending binary data see
`Socket.write`

```
var req = require("http").request({
  host: "192.168.1.10", path: "/data", method: "POST",
  headers: {"Content-Type": "application/json"}
}, function(res) {
  print("Status", res.statusCode);
});
req.write(JSON.stringify({temperature:21}));
req.end();
```
*/
// Re-use existing

/*JSON{
  "type" : "method",
  "class" : "httpCRq",
  "name" : "end",
  "generate" : "jswrap_net_socket_end",
  "params" : [
    ["data","JsVar","A string containing data to send"]
  ]
}
Finish this HTTP request - optional data to append as an argument

See `Socket.write` for more information about the data argument

```
var req = require("http").request({host: "192.168.1.10", path: "/data", method: "POST"}, function(res) {
  print("Status", res.statusCode);
});
req.end("Hello World"); // send data and finish the request
```
*/
// Re-use existing


