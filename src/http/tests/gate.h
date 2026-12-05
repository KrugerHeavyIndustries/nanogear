#ifndef NANOGEAR_HTTP_TESTS_GATE_H
#define NANOGEAR_HTTP_TESTS_GATE_H

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace testing
{
   /*! Counts arrivals and lets threads block until opened (C++17 stand-in for std::latch). */
   class Gate
   {
   public:
      void open()
      {
         { std::lock_guard<std::mutex> l(m); opened = true; }
         cv.notify_all();
      }

      /*! Record an arrival, then block until open() (or timeout). */
      bool arriveAndWait(std::chrono::milliseconds timeout = std::chrono::seconds(5))
      {
         std::unique_lock<std::mutex> l(m);
         ++arrivals;
         cv.notify_all();
         return cv.wait_for(l, timeout, [this] { return opened; });
      }

      /*! Block until at least n arrivals (or timeout). */
      bool waitForArrivals(int n, std::chrono::milliseconds timeout = std::chrono::seconds(5))
      {
         std::unique_lock<std::mutex> l(m);
         return cv.wait_for(l, timeout, [&] { return arrivals >= n; });
      }

   private:
      std::mutex m;
      std::condition_variable cv;
      int arrivals = 0;
      bool opened = false;
   };
}

#endif
