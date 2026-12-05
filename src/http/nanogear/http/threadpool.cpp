/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/threadpool.h>

#include <cstdio>
#include <exception>

#include <nanogear/logger.h>

namespace nanogear::http
{
   namespace
   {
      nanogear::Logger& httpLog = nanogear::Log::get("nanogear.http");
   }

   ThreadPool::ThreadPool(std::size_t threads, std::size_t maxQueued) :
      m_maxQueued(maxQueued)
   {
      if (threads == 0)
         threads = 1;
      m_threads.reserve(threads);
      try {
         for (std::size_t i = 0; i < threads; ++i)
            m_threads.emplace_back([this] { workerLoop(); });
      } catch (...) {
         shutdown(); // join whatever did start
         throw;
      }
   }

   ThreadPool::~ThreadPool()
   {
      shutdown();
   }

   bool ThreadPool::trySubmit(Task task)
   {
      {
         std::lock_guard<std::mutex> lock(m_mutex);
         if (m_stopping)
            return false;
         if (m_maxQueued != 0 && m_queue.size() >= m_maxQueued) {
            m_rejected.fetch_add(1, std::memory_order_relaxed);
            return false;
         }
         m_queue.push_back(std::move(task));
      }
      m_available.notify_one();
      return true;
   }

   void ThreadPool::shutdown()
   {
      std::deque<Task> discarded;
      {
         std::lock_guard<std::mutex> lock(m_mutex);
         m_stopping = true;
         discarded.swap(m_queue);
      }
      m_available.notify_all();
      for (std::thread& t : m_threads)
         if (t.joinable())
            t.join();
      // discarded tasks are destroyed here, outside the lock
   }

   std::size_t ThreadPool::queued() const
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      return m_queue.size();
   }

   void ThreadPool::workerLoop()
   {
      for (;;) {
         Task task;
         {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_available.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_stopping)
               return;
            task = std::move(m_queue.front());
            m_queue.pop_front();
         }
         // A throwing task must not take the worker (and, via std::terminate, the process) down.
         try {
            task();
         } catch (const std::exception& e) {
            NG_LOG_ERROR(httpLog, "exception escaped worker task: {}", e.what());
         } catch (...) {
            NG_LOG_ERROR(httpLog, "non-standard exception escaped worker task");
         }
      }
   }
}
