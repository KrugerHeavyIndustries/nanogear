/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_REACTOR_H
#define NANOGEAR_HTTP_REACTOR_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <nanogear/http/demultiplexer.h>
#include <nanogear/http/eventhandler.h>

namespace nanogear::http
{
   /*!
    * \class Reactor
    * \brief The "initiation dispatcher" participant of the reactor pattern.
    *
    * A single-threaded event loop: it waits on a Demultiplexer for readiness on
    * the handles of registered EventHandlers and dispatches to them. It also
    * provides one-shot timers and a thread-safe post() queue.
    *
    * All methods except post() and stop() must be called from the thread that
    * runs the loop (or before the loop is started).
    */
   class Reactor
   {
   public:
      using Clock = std::chrono::steady_clock;
      using TimerId = std::uint64_t;
      using Task = std::function<void()>;

      explicit Reactor(Backend backend = Backend::Default);
      ~Reactor();

      Reactor(const Reactor&) = delete;
      Reactor& operator=(const Reactor&) = delete;

      /*! Register a (non-owned) handler for the given Event mask. */
      void registerHandler(EventHandler* handler, unsigned events);

      /*! Change the Event mask of a registered handler. */
      void modifyHandler(EventHandler* handler, unsigned events);

      /*!
       * Deregister a handler. Safe to call from within one of its callbacks;
       * no further callbacks will be delivered to it.
       */
      void removeHandler(EventHandler* handler);

      /*! Run cb once, after at least delay. */
      TimerId scheduleTimer(std::chrono::milliseconds delay, Task cb);

      /*! Cancel a pending timer; unknown/expired ids are ignored. */
      void cancelTimer(TimerId id);

      /*!
       * Queue a task to run on the reactor thread after the current dispatch
       * cycle. Thread-safe: wakes the loop if it is blocked.
       */
      void post(Task task);

      /*! Run the event loop until stop() is called. */
      void run();

      /*! Run a single wait/dispatch cycle, blocking at most timeoutMs (-1 = no limit). */
      void runOnce(int timeoutMs = -1);

      /*! Ask run() to return. Thread-safe. */
      void stop();

      bool isRunning() const { return m_running.load(); }

      const char* backendName() const { return m_demux->name(); }

   private:
      class Waker;

      int nextTimeoutMs(int requested) const;
      void runExpiredTimers();
      void runPostedTasks();

      std::unique_ptr<Demultiplexer> m_demux;
      std::unordered_map<int, EventHandler*> m_handlers;
      std::vector<ReadyEvent> m_ready;

      std::map<std::pair<Clock::time_point, TimerId>, Task> m_timers;
      std::unordered_map<TimerId, Clock::time_point> m_timerIndex;
      TimerId m_nextTimerId = 1;

      mutable std::mutex m_postMutex;
      std::vector<Task> m_posted;

      std::unique_ptr<Waker> m_waker;
      std::atomic<bool> m_running{false};
      std::atomic<bool> m_stopRequested{false};
   };
}

#endif
