/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/reactor.h>
#include <nanogear/http/socket.h>

#include <cerrno>
#include <stdexcept>
#include <system_error>

#include <unistd.h>

namespace nanogear::http
{
   /*
    * Self-pipe used to interrupt a blocking wait from another thread.
    */
   class Reactor::Waker : public EventHandler
   {
   public:
      Waker()
      {
         int fds[2];
         if (::pipe(fds) < 0)
            throw std::system_error(errno, std::generic_category(), "pipe");
         m_read = Socket(fds[0]);
         m_write = Socket(fds[1]);
         setNonBlocking(fds[0]);
         setNonBlocking(fds[1]);
         setCloseOnExec(fds[0]);
         setCloseOnExec(fds[1]);
      }

      int handle() const override { return m_read.fd(); }

      void handleRead() override
      {
         char buf[64];
         while (::read(m_read.fd(), buf, sizeof(buf)) > 0) {
         }
      }

      void wake()
      {
         char c = 1;
         // EAGAIN means the pipe is already full: a wake-up is pending anyway.
         [[maybe_unused]] ssize_t n = ::write(m_write.fd(), &c, 1);
      }

   private:
      Socket m_read;
      Socket m_write;
   };

   Reactor::Reactor(Backend backend) :
      m_demux(makeDemultiplexer(backend)),
      m_waker(std::make_unique<Waker>())
   {
      registerHandler(m_waker.get(), ReadEvent);
   }

   Reactor::~Reactor()
   {
      m_demux->remove(m_waker->handle());
   }

   void Reactor::registerHandler(EventHandler* handler, unsigned events)
   {
      int fd = handler->handle();
      if (m_handlers.count(fd))
         throw std::invalid_argument("a handler is already registered for this fd");
      m_demux->add(fd, events);
      m_handlers[fd] = handler;
   }

   void Reactor::modifyHandler(EventHandler* handler, unsigned events)
   {
      m_demux->modify(handler->handle(), events);
   }

   void Reactor::removeHandler(EventHandler* handler)
   {
      int fd = handler->handle();
      auto it = m_handlers.find(fd);
      if (it == m_handlers.end() || it->second != handler)
         return;
      m_demux->remove(fd);
      m_handlers.erase(it);
   }

   Reactor::TimerId Reactor::scheduleTimer(std::chrono::milliseconds delay, Task cb)
   {
      TimerId id = m_nextTimerId++;
      Clock::time_point when = Clock::now() + delay;
      m_timers.emplace(std::make_pair(when, id), std::move(cb));
      m_timerIndex.emplace(id, when);
      return id;
   }

   void Reactor::cancelTimer(TimerId id)
   {
      auto it = m_timerIndex.find(id);
      if (it == m_timerIndex.end())
         return;
      m_timers.erase(std::make_pair(it->second, id));
      m_timerIndex.erase(it);
   }

   void Reactor::post(Task task)
   {
      {
         std::lock_guard<std::mutex> lock(m_postMutex);
         m_posted.push_back(std::move(task));
      }
      m_waker->wake();
   }

   void Reactor::stop()
   {
      m_stopRequested = true;
      m_waker->wake();
   }

   void Reactor::run()
   {
      m_running = true;
      while (!m_stopRequested.load())
         runOnce(-1);
      m_stopRequested = false;
      m_running = false;
   }

   int Reactor::nextTimeoutMs(int requested) const
   {
      {
         // Pending tasks must run promptly.
         std::lock_guard<std::mutex> lock(m_postMutex);
         if (!m_posted.empty())
            return 0;
      }
      if (m_timers.empty())
         return requested;

      auto until = m_timers.begin()->first.first - Clock::now();
      // Round up so we never wake before the timer is due.
      auto ms = std::chrono::ceil<std::chrono::milliseconds>(until).count();
      int timerMs = ms < 0 ? 0 : static_cast<int>(std::min<long long>(ms, 1 << 30));
      return requested < 0 ? timerMs : std::min(requested, timerMs);
   }

   void Reactor::runOnce(int timeoutMs)
   {
      m_ready.clear();
      m_demux->wait(m_ready, nextTimeoutMs(timeoutMs));

      for (const ReadyEvent& ev : m_ready) {
         // Look the handler up for every callback: an earlier callback in this
         // cycle may have removed it (and possibly destroyed it).
         auto find = [&]() -> EventHandler* {
            auto it = m_handlers.find(ev.fd);
            return it == m_handlers.end() ? nullptr : it->second;
         };

         EventHandler* h = find();
         if (h && ev.error) {
            h->handleError();
            continue;
         }
         if (h && (ev.events & ReadEvent))
            h->handleRead();
         if ((ev.events & WriteEvent) && (h = find()))
            h->handleWrite();
      }

      runExpiredTimers();
      runPostedTasks();
   }

   void Reactor::runExpiredTimers()
   {
      Clock::time_point now = Clock::now();
      while (!m_timers.empty() && m_timers.begin()->first.first <= now) {
         auto it = m_timers.begin();
         Task task = std::move(it->second);
         m_timerIndex.erase(it->first.second);
         m_timers.erase(it);
         task();
      }
   }

   void Reactor::runPostedTasks()
   {
      std::vector<Task> tasks;
      {
         std::lock_guard<std::mutex> lock(m_postMutex);
         tasks.swap(m_posted);
      }
      for (Task& t : tasks)
         t();
   }
}
