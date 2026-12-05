#include <doctest/doctest.h>

#include <nanogear/http/threadpool.h>

#include "gate.h"

#include <atomic>
#include <set>
#include <stdexcept>
#include <thread>

using namespace nanogear::http;
using testing::Gate;

TEST_CASE("threadpool: runs every task")
{
   std::atomic<int> count{0};
   {
      ThreadPool pool(4);
      for (int i = 0; i < 1000; ++i)
         REQUIRE(pool.trySubmit([&] { ++count; }));
      // Wait for completion before the destructor (which discards queued tasks).
      while (count < 1000)
         std::this_thread::yield();
   }
   CHECK(count == 1000);
}

TEST_CASE("threadpool: tasks really run concurrently")
{
   constexpr int kThreads = 4;
   ThreadPool pool(kThreads);
   CHECK(pool.threadCount() == kThreads);

   Gate gate;
   std::mutex m;
   std::set<std::thread::id> ids;
   for (int i = 0; i < kThreads; ++i)
      pool.trySubmit([&] {
         { std::lock_guard<std::mutex> l(m); ids.insert(std::this_thread::get_id()); }
         gate.arriveAndWait();
      });

   // Only possible if all kThreads tasks are blocked at the same time.
   CHECK(gate.waitForArrivals(kThreads));
   gate.open();
   pool.shutdown();
   CHECK(ids.size() == kThreads);
}

TEST_CASE("threadpool: a zero thread count still gives one worker")
{
   ThreadPool pool(0);
   CHECK(pool.threadCount() == 1);
}

TEST_CASE("threadpool: bounded queue rejects when full")
{
   ThreadPool pool(1, 2);
   Gate gate;
   REQUIRE(pool.trySubmit([&] { gate.arriveAndWait(); })); // occupies the worker
   REQUIRE(gate.waitForArrivals(1));

   CHECK(pool.trySubmit([] {}));
   CHECK(pool.trySubmit([] {}));
   CHECK(pool.queued() == 2);
   CHECK_FALSE(pool.trySubmit([] {})); // queue full

   gate.open();
   while (pool.queued() > 0)
      std::this_thread::yield();
   CHECK(pool.trySubmit([] {})); // room again
}

TEST_CASE("threadpool: shutdown discards queued tasks and rejects new ones")
{
   std::atomic<int> ran{0};
   ThreadPool pool(1);
   Gate gate;
   pool.trySubmit([&] { gate.arriveAndWait(); ++ran; });
   REQUIRE(gate.waitForArrivals(1));
   for (int i = 0; i < 10; ++i)
      pool.trySubmit([&] { ++ran; });

   std::thread opener([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      gate.open();
   });
   pool.shutdown(); // waits for the running task only
   opener.join();

   CHECK(ran == 1);
   CHECK_FALSE(pool.trySubmit([] {}));
   pool.shutdown(); // idempotent
}

TEST_CASE("threadpool: a throwing task does not kill its worker")
{
   ThreadPool pool(1);
   std::atomic<bool> after{false};
   pool.trySubmit([] { throw std::runtime_error("task failure (expected in test)"); });
   pool.trySubmit([&] { after = true; });
   while (!after)
      std::this_thread::yield();
   CHECK(after);
}
