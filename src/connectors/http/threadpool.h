/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_THREADPOOL_H
#define NANOGEAR_HTTP_THREADPOOL_H

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace nanogear::http
{
   /*!
    * \class ThreadPool
    * \brief Fixed-size pool of worker threads fed by a bounded FIFO queue.
    *
    * Used by HttpServer to run request handlers off the reactor thread. The
    * queue bound gives the server a way to shed load (trySubmit() fails)
    * instead of buffering an unbounded backlog.
    */
   class ThreadPool
   {
   public:
      using Task = std::function<void()>;

      /*!
       * \param threads number of worker threads (at least 1)
       * \param maxQueued maximum number of tasks waiting for a worker; 0 = unbounded
       */
      explicit ThreadPool(std::size_t threads, std::size_t maxQueued = 0);

      /*! Equivalent to shutdown(). */
      ~ThreadPool();

      ThreadPool(const ThreadPool&) = delete;
      ThreadPool& operator=(const ThreadPool&) = delete;

      /*!
       * Queue a task. Thread-safe.
       * \return false if the queue is full or the pool has been shut down
       */
      bool trySubmit(Task task);

      /*!
       * Stop accepting tasks, discard those still queued and join the workers
       * after they finish their current task. Idempotent. Must not be called
       * from a worker thread.
       */
      void shutdown();

      std::size_t threadCount() const { return m_threads.size(); }

      /*! \return the number of tasks waiting for a worker */
      std::size_t queued() const;

      /*! \return how many trySubmit() calls failed because the queue was full, ever */
      std::uint64_t rejectedCount() const { return m_rejected.load(std::memory_order_relaxed); }

   private:
      void workerLoop();

      const std::size_t m_maxQueued;
      mutable std::mutex m_mutex;
      std::condition_variable m_available;
      std::deque<Task> m_queue;
      bool m_stopping = false;
      std::atomic<std::uint64_t> m_rejected{0};
      std::vector<std::thread> m_threads;
   };
}

#endif
