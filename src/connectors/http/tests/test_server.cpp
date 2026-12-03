#include "testclient.h"

#include <atomic>
#include <vector>

using namespace testing;

namespace
{
   std::vector<Backend> backends()
   {
      std::vector<Backend> out{Backend::Poll};
      if (isBackendAvailable(Backend::Kqueue))
         out.push_back(Backend::Kqueue);
      if (isBackendAvailable(Backend::Epoll))
         out.push_back(Backend::Epoll);
      return out;
   }

   ServerOptions withBackend(Backend b)
   {
      ServerOptions o;
      o.backend = b;
      return o;
   }

   const char* backendLabel(Backend b)
   {
      switch (b) {
      case Backend::Poll: return "poll";
      case Backend::Kqueue: return "kqueue";
      case Backend::Epoll: return "epoll";
      default: return "default";
      }
   }

   // Echo handler: reports method, path, query and body back to the client.
   HttpResponse echo(const HttpRequest& r)
   {
      HttpResponse resp(200, r.method + " " + r.path + "?" + r.query + " [" + r.body + "]", "text/plain");
      return resp;
   }
}

TEST_CASE("server: GET, keep-alive and response headers")
{
   for (Backend b : backends()) {
      std::string backend = backendLabel(b);
      CAPTURE(backend);
      RunningServer srv(echo, withBackend(b));
      Client c(srv.port());

      c.send(get("/a?x=1"));
      auto r1 = c.read();
      CHECK(r1.status == 200);
      CHECK(r1.body == "GET /a?x=1 []");
      CHECK(r1.header("Content-Type") == "text/plain");
      CHECK_FALSE(r1.header("Date").empty());
      CHECK(r1.header("Connection").empty());

      // Same connection, second request.
      c.send(get("/b"));
      auto r2 = c.read();
      CHECK(r2.body == "GET /b? []");
   }
}

TEST_CASE("server: pipelined requests are answered in order")
{
   for (Backend b : backends()) {
      std::string backend = backendLabel(b);
      CAPTURE(backend);
      RunningServer srv(echo, withBackend(b));
      Client c(srv.port());
      c.send(get("/1") + "POST /2 HTTP/1.1\r\nHost: t\r\nContent-Length: 4\r\n\r\nbody" + get("/3"));
      CHECK(c.read().body == "GET /1? []");
      CHECK(c.read().body == "POST /2? [body]");
      CHECK(c.read().body == "GET /3? []");
   }
}

TEST_CASE("server: Connection: close and HTTP/1.0")
{
   RunningServer srv(echo);
   {
      Client c(srv.port());
      c.send(get("/", "Connection: close\r\n"));
      auto r = c.read();
      CHECK(r.status == 200);
      CHECK(r.header("Connection") == "close");
      CHECK(c.closedByPeer());
   }
   {
      Client c(srv.port());
      c.send("GET / HTTP/1.0\r\n\r\n");
      auto r = c.read();
      CHECK(r.header("Connection") == "close");
      CHECK(c.closedByPeer());
   }
   {
      Client c(srv.port());
      c.send("GET /ka HTTP/1.0\r\nConnection: keep-alive\r\n\r\n");
      auto r = c.read();
      CHECK(r.header("Connection") == "keep-alive");
      c.send("GET /again HTTP/1.0\r\n\r\n");
      CHECK(c.read().body == "GET /again? []");
   }
}

TEST_CASE("server: handler may close the connection")
{
   RunningServer srv([](const HttpRequest&) {
      HttpResponse r(200, "bye");
      r.setHeader("Connection", "close");
      return r;
   });
   Client c(srv.port());
   c.send(get("/"));
   CHECK(c.read().body == "bye");
   CHECK(c.closedByPeer());
}

TEST_CASE("server: HEAD omits the body but keeps Content-Length")
{
   RunningServer srv([](const HttpRequest&) { return HttpResponse(200, "twelve bytes", "text/plain"); });
   Client c(srv.port());
   c.send("HEAD / HTTP/1.1\r\nHost: t\r\n\r\n");
   auto r = c.read(true);
   CHECK(r.status == 200);
   CHECK(r.header("Content-Length") == "12");
   // Next response must start immediately: proves no body bytes were sent.
   c.send(get("/"));
   CHECK(c.read().body == "twelve bytes");
}

TEST_CASE("server: chunked request bodies")
{
   RunningServer srv(echo);
   Client c(srv.port());
   c.send("POST /up HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n");
   CHECK(c.read().body == "POST /up? [abcde]");
}

TEST_CASE("server: requests trickled byte by byte")
{
   RunningServer srv(echo);
   Client c(srv.port());
   std::string req = "POST /slow HTTP/1.1\r\nHost: t\r\nContent-Length: 5\r\n\r\nhello";
   for (char ch : req) {
      c.send(std::string(1, ch));
      std::this_thread::sleep_for(std::chrono::microseconds(200));
   }
   CHECK(c.read().body == "POST /slow? [hello]");
}

TEST_CASE("server: Expect: 100-continue")
{
   RunningServer srv(echo);
   Client c(srv.port());
   c.send("PUT /x HTTP/1.1\r\nHost: t\r\nExpect: 100-continue\r\nContent-Length: 3\r\n\r\n");
   auto interim = c.read();
   CHECK(interim.status == 100);
   c.send("abc");
   auto r = c.read();
   CHECK(r.status == 200);
   CHECK(r.body == "PUT /x? [abc]");
}

TEST_CASE("server: malformed request gets 400 and the connection is closed")
{
   RunningServer srv(echo);
   Client c(srv.port());
   c.send("THIS IS NOT HTTP\r\n\r\n");
   auto r = c.read();
   CHECK(r.status == 400);
   CHECK(r.header("Connection") == "close");
   CHECK(c.closedByPeer());
}

TEST_CASE("server: oversized body gets 413 even while the client keeps sending")
{
   ServerOptions o;
   o.connection.limits.maxBodyBytes = 1024;
   RunningServer srv(echo, o);
   Client c(srv.port());
   // Announce too much and send a good chunk of it before reading: the server
   // must answer and linger instead of resetting the connection.
   c.send("POST / HTTP/1.1\r\nHost: t\r\nContent-Length: 100000\r\n\r\n" + std::string(64 * 1024, 'x'));
   auto r = c.read();
   CHECK(r.status == 413);
   CHECK(r.header("Connection") == "close");
}

TEST_CASE("server: large responses are delivered completely (write backpressure)")
{
   for (Backend b : backends()) {
      std::string backend = backendLabel(b);
      CAPTURE(backend);
      std::string big(8 * 1024 * 1024, '\0');
      for (size_t i = 0; i < big.size(); ++i)
         big[i] = static_cast<char>('a' + i % 26);
      RunningServer srv([&](const HttpRequest&) { return HttpResponse(200, big, "application/octet-stream"); },
                        withBackend(b));
      Client c(srv.port());
      // Pipeline two so the second waits behind a full socket buffer.
      c.send(get("/") + get("/"));
      std::this_thread::sleep_for(std::chrono::milliseconds(50)); // let the send buffer fill
      auto r1 = c.read();
      auto r2 = c.read();
      CHECK(r1.body.size() == big.size());
      CHECK(r1.body == big);
      CHECK(r2.body == big);
   }
}

TEST_CASE("server: exceptions in the handler become 500")
{
   RunningServer srv([](const HttpRequest& r) -> HttpResponse {
      if (r.path == "/boom")
         throw std::runtime_error("kaboom");
      return HttpResponse(200, "fine");
   });
   Client c(srv.port());
   c.send(get("/boom"));
   CHECK(c.read().status == 500);
   c.send(get("/ok"));
   CHECK(c.read().body == "fine"); // connection survives
}

TEST_CASE("server: idle connections time out")
{
   ServerOptions o;
   o.connection.idleTimeout = std::chrono::milliseconds(100);
   RunningServer srv(echo, o);
   Client c(srv.port());
   c.send(get("/"));
   CHECK(c.read().status == 200);
   std::this_thread::sleep_for(std::chrono::milliseconds(300));
   CHECK(c.closedByPeer());
}

TEST_CASE("server: client half-close after pipelined requests still gets every response")
{
   RunningServer srv(echo);
   Client c(srv.port());
   c.send(get("/1") + get("/2"));
   c.shutdownWrite();
   CHECK(c.read().body == "GET /1? []");
   CHECK(c.read().body == "GET /2? []");
   CHECK(c.closedByPeer());
}

TEST_CASE("server: many concurrent clients")
{
   for (Backend b : backends()) {
      std::string backend = backendLabel(b);
      CAPTURE(backend);
      RunningServer srv(echo, withBackend(b));
      constexpr int kClients = 64;
      std::vector<std::unique_ptr<Client>> clients;
      for (int i = 0; i < kClients; ++i) {
         clients.push_back(std::make_unique<Client>(srv.port()));
         clients.back()->send(get("/" + std::to_string(i)));
      }
      int ok = 0;
      for (int i = 0; i < kClients; ++i)
         ok += clients[i]->read().body == "GET /" + std::to_string(i) + "? []";
      CHECK(ok == kClients);
   }
}

TEST_CASE("server: closed connections are reclaimed")
{
   RunningServer srv(echo);
   for (int i = 0; i < 10; ++i) {
      Client c(srv.port());
      c.send(get("/", "Connection: close\r\n"));
      c.read();
      CHECK(c.closedByPeer());
   }
   // Give the reactor a moment to run the deferred deletions, then check from its thread.
   std::atomic<size_t> count{999};
   std::atomic<bool> done{false};
   std::this_thread::sleep_for(std::chrono::milliseconds(50));
   srv.server().reactor().post([&] { count = srv.server().connectionCount(); done = true; });
   while (!done)
      std::this_thread::yield();
   CHECK(count == 0);
}
