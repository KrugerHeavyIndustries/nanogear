Nanogear
======

Description 
------

Nanogear is a C++ library for building client and server side RESTful applications

History
------

Nanogear was originally written by Lorenzo Villani but has languished unfinished and unappreciated since 2008. I have always felt it had unrealised potential but have never had the time to hack on it. Until now. 

The original repository can be found [here](https://code.google.com/p/nanogear/)

Quickstart
------

After cloning the repository make a parallel build directory 

### Macintosh 

#### With Unix Makefiles

```bash
cmake -B build -G "Unix Makefiles" -DWITH_EXAMPLES=1
cmake --build build --parallel 1 -v
```

#### With Xcode
```bash
cmake -B build -G Xcode -DWITH_EXAMPLES=1 ..
open build/nanogear.xcodeproj
```

Hack away


HTTP connectors
------

Nanogear ships two server connectors; pick one when attaching a server to your `Application`.

### Native (reactor based) — `NanogearHTTPConnector`

A dependency-free HTTP/1.1 server written in C++17 on POSIX sockets, built around the reactor pattern:

| Reactor role | Class |
|---|---|
| Synchronous event demultiplexer | `Demultiplexer` — kqueue (macOS/BSD), epoll (Linux), poll (fallback) |
| Initiation dispatcher | `Reactor` — handler registry, event loop, timers, thread-safe `post()`/`stop()` |
| Event handlers | `Acceptor` (listening socket), `HttpConnection` (one per client) |

It supports persistent connections, pipelining, chunked request bodies, `Expect: 100-continue`,
write backpressure, idle timeouts and request size limits, and rejects ambiguous framing to prevent
request smuggling. Requests are handled on the reactor thread, so keep resource handlers non-blocking.

```cpp
#include <http/httpserver.h>

int main(int argc, char** argv) {
    MyApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create(8080));
    return app.exec();
}
```

Link against `NanogearHTTPConnector`. Use `nanogear::http::ServerOptions` to set the bind address, backend,
timeouts and limits. See `examples/native`.

### Mongoose — `NanogearMongooseHTTPConnector`

Wraps the bundled mongoose C library: `#include <mongoose/mongoose_cpp.h>` and `nanogear::HTTPServer_Create()`.

Running the tests
------

```bash
cmake -B build && cmake --build build && (cd build && ctest --output-on-failure)
```
