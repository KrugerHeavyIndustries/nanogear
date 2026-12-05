#include <doctest/doctest.h>

#include <nanogear/http/reactor.h>
#include <nanogear/http/socket.h>

#include <atomic>
#include <thread>
#include <vector>

#include <sys/socket.h>
#include <unistd.h>

using namespace nanogear::http;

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

   struct SocketPair
   {
      Socket a, b;
      SocketPair()
      {
         int fds[2];
         REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
         a = Socket(fds[0]);
         b = Socket(fds[1]);
         setNonBlocking(fds[0]);
         setNonBlocking(fds[1]);
      }
   };

   struct CountingHandler : EventHandler
   {
      int fd;
      int reads = 0, writes = 0;
      std::function<void()> onRead;
      explicit CountingHandler(int f) : fd(f) {}
      int handle() const override { return fd; }
      void handleRead() override
      {
         ++reads;
         char buf[64];
         while (::read(fd, buf, sizeof(buf)) > 0) {
         }
         if (onRead)
            onRead();
      }
      void handleWrite() override { ++writes; }
   };
}

TEST_CASE("reactor: default backend is the native one")
{
   Reactor reactor;
#if defined(__APPLE__)
   CHECK(std::string(reactor.backendName()) == "kqueue");
#elif defined(__linux__)
   CHECK(std::string(reactor.backendName()) == "epoll");
#endif
}

TEST_CASE("reactor: dispatches read and write readiness")
{
   for (Backend backend : backends()) {
      Reactor reactor(backend);
      CAPTURE(reactor.backendName());
      SocketPair sp;
      CountingHandler h(sp.a.fd());
      reactor.registerHandler(&h, ReadEvent);

      reactor.runOnce(0);
      CHECK(h.reads == 0);

      REQUIRE(::write(sp.b.fd(), "x", 1) == 1);
      reactor.runOnce(1000);
      CHECK(h.reads == 1);
      CHECK(h.writes == 0);

      reactor.modifyHandler(&h, WriteEvent);
      reactor.runOnce(1000);
      CHECK(h.writes == 1);

      reactor.modifyHandler(&h, NoEvent);
      REQUIRE(::write(sp.b.fd(), "y", 1) == 1);
      reactor.runOnce(0);
      CHECK(h.reads == 1);
      CHECK(h.writes == 1);

      reactor.removeHandler(&h);
   }
}

TEST_CASE("reactor: a handler removed during dispatch receives no further callbacks")
{
   for (Backend backend : backends()) {
      Reactor reactor(backend);
      CAPTURE(reactor.backendName());
      SocketPair p1, p2;
      CountingHandler h1(p1.a.fd()), h2(p2.a.fd());
      // Whichever runs first removes the other.
      h1.onRead = [&] { reactor.removeHandler(&h2); };
      h2.onRead = [&] { reactor.removeHandler(&h1); };
      reactor.registerHandler(&h1, ReadEvent);
      reactor.registerHandler(&h2, ReadEvent);

      REQUIRE(::write(p1.b.fd(), "x", 1) == 1);
      REQUIRE(::write(p2.b.fd(), "x", 1) == 1);
      reactor.runOnce(1000);
      CHECK(h1.reads + h2.reads == 1);

      reactor.removeHandler(&h1);
      reactor.removeHandler(&h2);
   }
}

TEST_CASE("reactor: duplicate registration is rejected")
{
   Reactor reactor;
   SocketPair sp;
   CountingHandler h(sp.a.fd());
   reactor.registerHandler(&h, ReadEvent);
   CHECK_THROWS_AS(reactor.registerHandler(&h, ReadEvent), std::invalid_argument);
   reactor.removeHandler(&h);
}

TEST_CASE("reactor: timers fire in order and can be cancelled")
{
   Reactor reactor;
   std::vector<int> fired;
   reactor.scheduleTimer(std::chrono::milliseconds(30), [&] { fired.push_back(3); });
   reactor.scheduleTimer(std::chrono::milliseconds(10), [&] { fired.push_back(1); });
   Reactor::TimerId cancelled = reactor.scheduleTimer(std::chrono::milliseconds(20), [&] { fired.push_back(2); });
   reactor.scheduleTimer(std::chrono::milliseconds(40), [&] { reactor.stop(); });
   reactor.cancelTimer(cancelled);
   reactor.cancelTimer(9999); // unknown id is ignored

   auto start = Reactor::Clock::now();
   reactor.run();
   auto elapsed = Reactor::Clock::now() - start;

   CHECK(fired == std::vector<int>{1, 3});
   CHECK(elapsed >= std::chrono::milliseconds(40));
   CHECK(elapsed < std::chrono::seconds(2));
}

TEST_CASE("reactor: a timer can schedule another timer")
{
   Reactor reactor;
   int count = 0;
   std::function<void()> tick = [&] {
      if (++count < 3)
         reactor.scheduleTimer(std::chrono::milliseconds(1), tick);
      else
         reactor.stop();
   };
   reactor.scheduleTimer(std::chrono::milliseconds(1), tick);
   reactor.run();
   CHECK(count == 3);
}

TEST_CASE("reactor: post() and stop() from another thread wake a blocked loop")
{
   for (Backend backend : backends()) {
      Reactor reactor(backend);
      CAPTURE(reactor.backendName());
      std::atomic<int> ran{0};
      std::thread loop([&] { reactor.run(); });

      while (!reactor.isRunning())
         std::this_thread::yield();

      for (int i = 0; i < 100; ++i)
         reactor.post([&] { ++ran; });
      reactor.post([&] { reactor.stop(); });

      loop.join();
      CHECK(ran == 100);
      CHECK_FALSE(reactor.isRunning());
   }
}
