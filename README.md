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

Nanogear depends on libmagic and [{fmt}](https://fmt.dev) (10 or later). An installed fmt is used if found
(e.g. `brew install fmt`); otherwise CMake fetches it.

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

### Using an installed Nanogear

Nanogear is two libraries: `Nanogear::Core` (resources, routing, representations, logging) and `Nanogear::HTTP`
(the HTTP server, which brings in Core). After `cmake --install build`, use them from another CMake project with:

```cmake
find_package(Nanogear REQUIRED COMPONENTS HTTP)
target_link_libraries(myapp Nanogear::HTTP)
```

Headers are included as `<nanogear/...>` and `<nanogear/http/...>`, both in the source tree and once installed.


HTTP server
------

### `Nanogear::HTTP`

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
#include <nanogear/http/httpserver.h>

int main(int argc, char** argv) {
    MyApplication app(argc, argv);
    app.setServer(nanogear::http::HttpServer_Create(8080));
    return app.exec();
}
```

Link against `Nanogear::HTTP`. Use `nanogear::http::ServerOptions` to set the bind address, backend,
timeouts and limits. See `examples/simple`.

#### Worker threads

By default handlers run on the reactor thread, so one slow or blocking handler stalls every connection.
Set `ServerOptions::workerThreads` (or pass it to `HttpServer_Create(port, workers)`) to run handlers on a
thread pool instead:

```cpp
nanogear::http::ServerOptions options;
options.workerThreads = std::thread::hardware_concurrency(); // more if handlers block on I/O
options.maxQueuedRequests = 1024;                            // beyond this, answer 503 + Retry-After
app.setServer(new nanogear::http::HttpServer(8080, options));
```

All socket I/O stays on the reactor thread; only the handler call moves to a worker, and its response
is posted back to the reactor. Each connection has at most one request in flight, so pipelined responses
stay in order, and parallelism comes from serving many connections at once.

With workers enabled, `Application::createRoot()` and the resources it returns are called concurrently
from several threads. A fresh resource tree per request (as in the examples) is safe; any state shared
between requests needs its own synchronisation.

Logging
------

Nanogear has built-in logging (`#include <nanogear/logger.h>`), used by the framework itself and available to applications.
Messages use [{fmt}](https://fmt.dev) positional formatting, the same syntax as C++20 `std::format`, and format strings
are checked at compile time.

```cpp
static nanogear::Logger& log = nanogear::Log::get("myapp.orders");

NG_LOG_INFO(log, "created order {} for {}", id, customer);
NG_LOG_DEBUG(log, "payload: {}", dump(order));     // not evaluated unless debug is enabled for myapp.orders
log.warn("retrying {1} in {0}ms", delayMs, id);   // no source location, otherwise the same
```

To log a type that only has an `operator<<`, include `<fmt/ostream.h>` and pass `fmt::streamed(value)`.

Output looks like:

```
2026-12-04T10:24:24.224Z INFO  [nanogear.http.access] (T1) 127.0.0.1 "GET / HTTP/1.1" 200 68 "-" "curl/8.7.1" 0.325ms
```

**Levels and loggers.** Levels are `Trace`, `Debug`, `Info` (the default), `Warn`, `Error` and `Off`. Logger names form a
dotted hierarchy: a level set on `nanogear.http` also applies to `nanogear.http.access`, unless that has its own.

**Configuration.** Either in code or, with no code changes, through the `NANOGEAR_LOG` environment variable using the same syntax:

```cpp
nanogear::Log::configure("info,nanogear.http=debug,nanogear.http.access=off");
```
```bash
NANOGEAR_LOG='warn,myapp=debug' ./myapp
```

**Sinks.** By default records go to stderr (coloured on a terminal). Replace or add destinations:

```cpp
nanogear::Log::setSink(std::make_shared<nanogear::FileSink>("/var/log/myapp.log"));  // reopen() after rotation
nanogear::Log::addSink(std::make_shared<nanogear::CallbackSink>(
    [](const nanogear::LogRecord& r, const std::string& line) { /* forward to syslog, spdlog, ... */ }));
```

`StreamSink` writes to any `std::ostream`, `MemorySink` captures records for tests, and every sink accepts a custom
formatter (e.g. to emit JSON). Logging is thread-safe; sinks receive one record at a time.

**Framework loggers.**

| Logger | What it reports |
|---|---|
| `nanogear.http` | native server start/stop, handler exceptions (error), accept failures, overload summaries (warn); connections and rejected requests (debug) |
| `nanogear.http.access` | one line per request, Combined Log Format fields plus duration |
| `nanogear.router` | requests with no matching route (debug), matches (trace) |

To strip Trace/Debug statements from a release build entirely, compile with `-DNANOGEAR_LOG_COMPILE_LEVEL=2`.

Running the tests
------

```bash
cmake -B build && cmake --build build && (cd build && ctest --output-on-failure)
```
