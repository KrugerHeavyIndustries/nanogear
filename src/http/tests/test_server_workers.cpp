#include "testclient.h"
#include "gate.h"

#include <atomic>
#include <set>
#include <vector>

using namespace testing;
using Clock = std::chrono::steady_clock;

namespace
{
   ServerOptions workers(std::size_t n, std::size_t maxQueued = 1024)
   {
      ServerOptions o;
      o.workerThreads = n;
      o.maxQueuedRequests = maxQueued;
      return o;
   }

   HttpResponse echo(const HttpRequest& r)
   {
      return HttpResponse(200, r.method + " " + r.path + " [" + r.body + "]", "text/plain");
   }

   void sleepFor(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

   template <typename F>
   bool eventually(F&& pred, std::chrono::milliseconds timeout = std::chrono::seconds(5))
   {
      auto deadline = Clock::now() + timeout;
      while (Clock::now() < deadline) {
         if (pred())
            return true;
         sleepFor(5);
      }
      return pred();
   }

   size_t connectionCount(RunningServer& srv)
   {
      std::atomic<size_t> count{0};
      std::atomic<bool> done{false};
      srv.server().reactor().post([&] { count = srv.server().connectionCount(); done = true; });
      while (!done)
         std::this_thread::yield();
      return count;
   }
}

TEST_CASE("workers: server creates a pool only when asked")
{
   RunningServer inlineSrv(echo);
   CHECK(inlineSrv.server().threadPool() == nullptr);
   RunningServer pooled(echo, workers(3));
   REQUIRE(pooled.server().threadPool() != nullptr);
   CHECK(pooled.server().threadPool()->threadCount() == 3);
}

TEST_CASE("workers: handlers run off the reactor thread")
{
   std::mutex m;
   std::set<std::thread::id> handlerThreads;
   RunningServer srv([&](const HttpRequest& r) {
      std::lock_guard<std::mutex> l(m);
      handlerThreads.insert(std::this_thread::get_id());
      return echo(r);
   }, workers(2));

   std::thread::id reactorThread;
   std::atomic<bool> done{false};
   srv.server().reactor().post([&] { reactorThread = std::this_thread::get_id(); done = true; });
   while (!done)
      std::this_thread::yield();

   Client c(srv.port());
   for (int i = 0; i < 5; ++i) {
      c.send(get("/"));
      CHECK(c.read().status == 200);
   }
   std::lock_guard<std::mutex> l(m);
   CHECK(handlerThreads.count(reactorThread) == 0);
}

TEST_CASE("workers: protocol behaviour is unchanged")
{
   RunningServer srv(echo, workers(4));
   Client c(srv.port());

   // keep-alive
   c.send(get("/a"));
   CHECK(c.read().body == "GET /a []");
   c.send(get("/b"));
   CHECK(c.read().body == "GET /b []");

   // HEAD
   c.send("HEAD /h HTTP/1.1\r\nHost: t\r\n\r\n");
   auto head = c.read(true);
   CHECK(head.header("Content-Length") == "10");

   // chunked body
   c.send("POST /c HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nhi\r\n0\r\n\r\n");
   CHECK(c.read().body == "POST /c [hi]");

   // 100-continue
   c.send("PUT /e HTTP/1.1\r\nHost: t\r\nExpect: 100-continue\r\nContent-Length: 2\r\n\r\n");
   CHECK(c.read().status == 100);
   c.send("ok");
   CHECK(c.read().body == "PUT /e [ok]");

   // Connection: close
   c.send(get("/bye", "Connection: close\r\n"));
   CHECK(c.read().header("Connection") == "close");
   CHECK(c.closedByPeer());
}

TEST_CASE("workers: a slow handler does not block other connections")
{
   Gate slowGate;
   RunningServer srv([&](const HttpRequest& r) {
      if (r.path == "/slow")
         slowGate.arriveAndWait();
      return echo(r);
   }, workers(4));

   Client slow(srv.port());
   slow.send(get("/slow"));
   REQUIRE(slowGate.waitForArrivals(1));

   // While /slow is blocked in its handler, other clients are still served.
   for (int i = 0; i < 5; ++i) {
      Client fast(srv.port());
      fast.send(get("/fast"));
      CHECK(fast.read().body == "GET /fast []");
   }

   slowGate.open();
   CHECK(slow.read().body == "GET /slow []");
}

TEST_CASE("workers: blocking handlers overlap")
{
   constexpr int kClients = 8;
   RunningServer srv([](const HttpRequest& r) {
      sleepFor(200);
      return echo(r);
   }, workers(kClients));

   std::vector<std::unique_ptr<Client>> clients;
   auto start = Clock::now();
   for (int i = 0; i < kClients; ++i) {
      clients.push_back(std::make_unique<Client>(srv.port()));
      clients.back()->send(get("/" + std::to_string(i)));
   }
   for (int i = 0; i < kClients; ++i)
      CHECK(clients[i]->read().body == "GET /" + std::to_string(i) + " []");
   auto elapsed = Clock::now() - start;

   // Serially this would take kClients * 200ms = 1.6s.
   CHECK(elapsed < std::chrono::milliseconds(kClients * 200 / 2));
}

TEST_CASE("workers: pipelined responses stay in request order")
{
   RunningServer srv([](const HttpRequest& r) {
      // Earlier requests take longer: out-of-order completion would show.
      sleepFor(std::stoi(r.path.substr(1)));
      return echo(r);
   }, workers(4));

   Client c(srv.port());
   c.send(get("/60") + get("/30") + get("/0") + get("/10"));
   CHECK(c.read().body == "GET /60 []");
   CHECK(c.read().body == "GET /30 []");
   CHECK(c.read().body == "GET /0 []");
   CHECK(c.read().body == "GET /10 []");
}

TEST_CASE("workers: overload is answered with 503")
{
   Gate gate;
   RunningServer srv([&](const HttpRequest& r) {
      gate.arriveAndWait();
      return echo(r);
   }, workers(1, 1));

   Client busy(srv.port());
   busy.send(get("/1"));
   REQUIRE(gate.waitForArrivals(1)); // the only worker is now occupied

   Client queued(srv.port());
   queued.send(get("/2"));
   REQUIRE(eventually([&] { return srv.server().threadPool()->queued() == 1; }));

   Client rejected(srv.port());
   rejected.send(get("/3"));
   auto r = rejected.read();
   CHECK(r.status == 503);
   CHECK(r.header("Retry-After") == "1");

   // The rejected connection stays usable once capacity returns.
   gate.open();
   CHECK(busy.read().body == "GET /1 []");
   CHECK(queued.read().body == "GET /2 []");
   rejected.send(get("/4"));
   CHECK(rejected.read().body == "GET /4 []");
}

TEST_CASE("workers: handler exceptions become 500")
{
   RunningServer srv([](const HttpRequest& r) -> HttpResponse {
      if (r.path == "/boom")
         throw std::runtime_error("kaboom (expected in test)");
      return echo(r);
   }, workers(2));
   Client c(srv.port());
   c.send(get("/boom"));
   CHECK(c.read().status == 500);
   c.send(get("/ok"));
   CHECK(c.read().body == "GET /ok []");
}

TEST_CASE("workers: client disconnecting mid-handler is handled")
{
   Gate gate;
   std::atomic<int> completed{0};
   RunningServer srv([&](const HttpRequest& r) {
      if (r.path == "/hold")
         gate.arriveAndWait();
      ++completed;
      return echo(r);
   }, workers(2));

   {
      Client c(srv.port());
      c.send(get("/hold"));
      REQUIRE(gate.waitForArrivals(1));
   } // client closes while its handler is still running

   sleepFor(50);   // let the reactor notice the close and destroy the connection
   gate.open();    // the late response must be dropped safely
   REQUIRE(eventually([&] { return completed == 1; }));
   CHECK(eventually([&] { return connectionCount(srv) == 0; }));

   Client after(srv.port());
   after.send(get("/after"));
   CHECK(after.read().body == "GET /after []");
}

TEST_CASE("workers: stopping the server while handlers run")
{
   std::atomic<int> started{0}, finished{0};
   {
      RunningServer srv([&](const HttpRequest& r) {
         ++started;
         sleepFor(150);
         ++finished;
         return echo(r);
      }, workers(4));

      std::vector<std::unique_ptr<Client>> clients;
      for (int i = 0; i < 4; ++i) {
         clients.push_back(std::make_unique<Client>(srv.port()));
         clients.back()->send(get("/"));
      }
      REQUIRE(eventually([&] { return started == 4; }));
   } // stop + destroy while all four handlers are mid-flight

   CHECK(finished == 4); // destruction joined the workers
}

TEST_CASE("workers: the idle timeout does not cut off a long-running handler")
{
   ServerOptions o = workers(2);
   o.connection.idleTimeout = std::chrono::milliseconds(100);
   RunningServer srv([](const HttpRequest& r) {
      sleepFor(300);
      return echo(r);
   }, o);

   Client c(srv.port());
   c.send(get("/long"));
   CHECK(c.read().body == "GET /long []");
   // ...but an idle connection still times out afterwards.
   sleepFor(300);
   CHECK(c.closedByPeer());
}

TEST_CASE("workers: many clients, many requests")
{
   std::atomic<int> handled{0};
   RunningServer srv([&](const HttpRequest& r) {
      ++handled;
      return echo(r);
   }, workers(8));

   constexpr int kClients = 32, kRequests = 20;
   std::vector<std::thread> threads;
   std::atomic<int> ok{0};
   for (int t = 0; t < kClients; ++t)
      threads.emplace_back([&, t] {
         Client c(srv.port());
         // Mix of sequential and pipelined requests.
         for (int i = 0; i < kRequests; i += 2) {
            std::string a = "/" + std::to_string(t) + "/" + std::to_string(i);
            std::string b = "/" + std::to_string(t) + "/" + std::to_string(i + 1);
            c.send(get(a) + get(b));
            ok += c.read().body == "GET " + a + " []";
            ok += c.read().body == "GET " + b + " []";
         }
      });
   for (auto& th : threads)
      th.join();
   CHECK(ok == kClients * kRequests);
   CHECK(handled == kClients * kRequests);
}
