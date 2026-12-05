#include "testclient.h"
#include "gate.h"

#include <nanogear/http/resourceadapter.h>

#include <nanogear/logger.h>
#include <nanogear/router.h>

#include <cstdlib>

using namespace testing;
using nanogear::Log;
using nanogear::LogLevel;
using nanogear::MemorySink;

namespace
{
   // Keep the test binary quiet unless the developer asks for logs via NANOGEAR_LOG.
   const bool quietByDefault = [] {
      if (!std::getenv("NANOGEAR_LOG"))
         Log::clearSinks();
      return true;
   }();

   /*! Capture log output for one test, then return to quiet. */
   struct Capture
   {
      std::shared_ptr<MemorySink> sink = std::make_shared<MemorySink>();
      explicit Capture(const char* spec = "info")
      {
         Log::reset();
         Log::configure(spec);
         Log::setSink(sink);
      }
      ~Capture()
      {
         Log::reset();
         Log::clearSinks();
      }
   };

   template <typename F>
   bool eventually(F&& pred)
   {
      for (int i = 0; i < 500 && !pred(); ++i)
         std::this_thread::sleep_for(std::chrono::milliseconds(5));
      return pred();
   }

   HttpResponse ok(const HttpRequest&) { return HttpResponse(200, "hello", "text/plain"); }
}

TEST_CASE("logging: server start and stop are logged")
{
   Capture c; // declared first: outlives the server
   int port;
   {
      RunningServer srv(ok);
      port = srv.port();
      REQUIRE(eventually([&] { return c.sink->contains("listening on 127.0.0.1:" + std::to_string(port)); }));
      CHECK(c.sink->contains("handlers on the reactor thread", "nanogear.http"));
   }
   CHECK(c.sink->contains("stopping", "nanogear.http"));

   RunningServer pooled(ok, [] { ServerOptions o; o.workerThreads = 3; return o; }());
   CHECK(eventually([&] { return c.sink->contains("3 worker threads"); }));
}

TEST_CASE("logging: one access log line per request")
{
   Capture c;
   RunningServer srv(ok);
   Client client(srv.port());

   client.send(get("/a?x=1", "User-Agent: curl/8.0\r\nReferer: http://ref/\r\n"));
   client.read();
   client.send("HEAD /h HTTP/1.1\r\nHost: t\r\n\r\n");
   client.read(true);

   REQUIRE(eventually([&] { return c.sink->size() >= 3; })); // listening + 2 requests
   CHECK(c.sink->contains("127.0.0.1 \"GET /a?x=1 HTTP/1.1\" 200 5 \"http://ref/\" \"curl/8.0\" ",
                          "nanogear.http.access"));
   CHECK(c.sink->contains("\"HEAD /h HTTP/1.1\" 200 0 \"-\" \"-\" ", "nanogear.http.access"));
   CHECK(c.sink->contains("ms", "nanogear.http.access"));
}

TEST_CASE("logging: rejected requests are access logged, with detail at debug")
{
   Capture c("info,nanogear.http=debug");
   RunningServer srv(ok);
   Client client(srv.port());
   client.send("NOT HTTP AT ALL\r\n\r\n");
   CHECK(client.read().status == 400);

   CHECK(eventually([&] { return c.sink->contains("\"-\" 400", "nanogear.http.access"); }));
   CHECK(c.sink->contains("rejecting request from 127.0.0.1: 400", "nanogear.http"));
   CHECK(eventually([&] { return c.sink->contains("opened from 127.0.0.1", "nanogear.http"); }));
}

TEST_CASE("logging: the access log can be switched off on its own")
{
   Capture c("info,nanogear.http.access=off");
   RunningServer srv([](const HttpRequest& r) -> HttpResponse {
      if (r.path == "/boom")
         throw std::runtime_error("kaboom");
      return ok(r);
   });
   Client client(srv.port());
   client.send(get("/fine"));
   client.read();
   client.send(get("/boom"));
   CHECK(client.read().status == 500);

   REQUIRE(eventually([&] {
      return c.sink->contains("unhandled exception in request handler for GET /boom: kaboom", "nanogear.http");
   }));
   for (const auto& e : c.sink->entries())
      CHECK(e.logger != "nanogear.http.access");
   for (const auto& e : c.sink->entries())
      if (e.message.find("kaboom") != std::string::npos)
         CHECK(e.level == LogLevel::Error);
}

TEST_CASE("logging: overload is summarised once a second")
{
   Capture c;
   Gate gate;
   ServerOptions o;
   o.workerThreads = 1;
   o.maxQueuedRequests = 1;
   RunningServer srv([&](const HttpRequest& r) {
      gate.arriveAndWait();
      return ok(r);
   }, o);

   Client busy(srv.port());
   busy.send(get("/1"));
   REQUIRE(gate.waitForArrivals(1));
   Client queued(srv.port());
   queued.send(get("/2"));
   REQUIRE(eventually([&] { return srv.server().threadPool()->queued() == 1; }));

   // A burst of rejections produces a single summary warning.
   Client rejected(srv.port());
   for (int i = 0; i < 10; ++i) {
      rejected.send(get("/x"));
      CHECK(rejected.read().status == 503);
   }
   gate.open();
   busy.read();
   queued.read();

   REQUIRE(eventually([&] { return c.sink->contains("10 request(s) answered 503"); }));
   CHECK(srv.server().threadPool()->rejectedCount() == 10);
   std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // quiet second: no repeat
   int warnings = 0;
   for (const auto& e : c.sink->entries())
      warnings += e.level == LogLevel::Warn && e.message.find("worker queue full") != std::string::npos;
   CHECK(warnings == 1);
}

TEST_CASE("logging: Router logs misses at debug")
{
   Capture c("info,nanogear.router=debug");
   Router router;
   HttpRequest r;
   r.method = "GET";
   r.path = "/nowhere";
   r.headers.emplace("Host", "t");
   CHECK(dispatchToResource(r, router).status == 404);
   CHECK(c.sink->contains("no route for /nowhere (404)", "nanogear.router"));
}
