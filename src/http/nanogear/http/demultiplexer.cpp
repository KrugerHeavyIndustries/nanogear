/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/demultiplexer.h>
#include <nanogear/http/eventhandler.h>

#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include <poll.h>
#include <unistd.h>

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define NANOGEAR_HAVE_KQUEUE 1
#include <sys/event.h>
#include <sys/time.h>
#endif

#if defined(__linux__)
#define NANOGEAR_HAVE_EPOLL 1
#include <sys/epoll.h>
#endif

namespace nanogear::http
{
   namespace
   {
      [[noreturn]] void throwErrno(const char* what)
      {
         throw std::system_error(errno, std::generic_category(), what);
      }

      // ------------------------------------------------------------------
      // poll(2): portable fallback
      // ------------------------------------------------------------------
      class PollDemultiplexer : public Demultiplexer
      {
      public:
         void add(int fd, unsigned events) override
         {
            if (m_index.count(fd))
               throw std::invalid_argument("fd already registered");
            m_index[fd] = m_fds.size();
            m_fds.push_back(pollfd{fd, toPoll(events), 0});
         }

         void modify(int fd, unsigned events) override
         {
            m_fds.at(m_index.at(fd)).events = toPoll(events);
         }

         void remove(int fd) override
         {
            auto it = m_index.find(fd);
            if (it == m_index.end())
               return;
            size_t i = it->second;
            m_index.erase(it);
            if (i != m_fds.size() - 1) {
               m_fds[i] = m_fds.back();
               m_index[m_fds[i].fd] = i;
            }
            m_fds.pop_back();
         }

         void wait(std::vector<ReadyEvent>& out, int timeoutMs) override
         {
            int n = ::poll(m_fds.data(), m_fds.size(), timeoutMs);
            if (n < 0) {
               if (errno == EINTR)
                  return;
               throwErrno("poll");
            }
            for (const pollfd& p : m_fds) {
               if (n == 0)
                  break;
               if (p.revents == 0)
                  continue;
               --n;
               unsigned ev = NoEvent;
               if (p.revents & (POLLIN | POLLHUP))
                  ev |= ReadEvent;
               if (p.revents & POLLOUT)
                  ev |= WriteEvent;
               out.push_back(ReadyEvent{p.fd, ev, (p.revents & (POLLERR | POLLNVAL)) != 0});
            }
         }

         const char* name() const override { return "poll"; }

      private:
         static short toPoll(unsigned events)
         {
            short e = 0;
            if (events & ReadEvent)
               e |= POLLIN;
            if (events & WriteEvent)
               e |= POLLOUT;
            return e;
         }

         std::vector<pollfd> m_fds;
         std::unordered_map<int, size_t> m_index;
      };

#ifdef NANOGEAR_HAVE_KQUEUE
      // ------------------------------------------------------------------
      // kqueue(2): BSD / macOS
      // ------------------------------------------------------------------
      class KqueueDemultiplexer : public Demultiplexer
      {
      public:
         KqueueDemultiplexer() : m_kq(::kqueue())
         {
            if (m_kq < 0)
               throwErrno("kqueue");
         }

         ~KqueueDemultiplexer() override { ::close(m_kq); }

         void add(int fd, unsigned events) override
         {
            if (m_interest.count(fd))
               throw std::invalid_argument("fd already registered");
            m_interest[fd] = NoEvent;
            apply(fd, NoEvent, events);
         }

         void modify(int fd, unsigned events) override
         {
            apply(fd, m_interest.at(fd), events);
         }

         void remove(int fd) override
         {
            auto it = m_interest.find(fd);
            if (it == m_interest.end())
               return;
            try {
               apply(fd, it->second, NoEvent);
            } catch (const std::system_error&) {
               // fd already closed: the kernel dropped its filters for us
            }
            m_interest.erase(fd);
         }

         void wait(std::vector<ReadyEvent>& out, int timeoutMs) override
         {
            timespec ts{};
            timespec* tsp = nullptr;
            if (timeoutMs >= 0) {
               ts.tv_sec = timeoutMs / 1000;
               ts.tv_nsec = (timeoutMs % 1000) * 1000000L;
               tsp = &ts;
            }
            struct kevent events[256];
            int n = ::kevent(m_kq, nullptr, 0, events, 256, tsp);
            if (n < 0) {
               if (errno == EINTR)
                  return;
               throwErrno("kevent");
            }
            for (int i = 0; i < n; ++i) {
               const struct kevent& e = events[i];
               int fd = static_cast<int>(e.ident);
               bool error = (e.flags & EV_ERROR) != 0;
               unsigned ev = NoEvent;
               if (e.filter == EVFILT_READ)
                  ev = ReadEvent;
               else if (e.filter == EVFILT_WRITE)
                  ev = WriteEvent;
               // EV_EOF on a read filter is delivered as readable: the handler
               // observes the hang-up via read() returning 0.
               out.push_back(ReadyEvent{fd, ev, error});
            }
         }

         const char* name() const override { return "kqueue"; }

      private:
         void apply(int fd, unsigned from, unsigned to)
         {
            struct kevent changes[2];
            int n = 0;
            if ((from ^ to) & ReadEvent)
               EV_SET(&changes[n++], fd, EVFILT_READ, (to & ReadEvent) ? EV_ADD : EV_DELETE, 0, 0, nullptr);
            if ((from ^ to) & WriteEvent)
               EV_SET(&changes[n++], fd, EVFILT_WRITE, (to & WriteEvent) ? EV_ADD : EV_DELETE, 0, 0, nullptr);
            if (n > 0 && ::kevent(m_kq, changes, n, nullptr, 0, nullptr) < 0)
               throwErrno("kevent(change)");
            m_interest[fd] = to;
         }

         int m_kq;
         std::unordered_map<int, unsigned> m_interest;
      };
#endif

#ifdef NANOGEAR_HAVE_EPOLL
      // ------------------------------------------------------------------
      // epoll(7): Linux
      // ------------------------------------------------------------------
      class EpollDemultiplexer : public Demultiplexer
      {
      public:
         EpollDemultiplexer() : m_ep(::epoll_create1(EPOLL_CLOEXEC))
         {
            if (m_ep < 0)
               throwErrno("epoll_create1");
         }

         ~EpollDemultiplexer() override { ::close(m_ep); }

         void add(int fd, unsigned events) override { control(EPOLL_CTL_ADD, fd, events); }

         void modify(int fd, unsigned events) override { control(EPOLL_CTL_MOD, fd, events); }

         void remove(int fd) override
         {
            epoll_event ev{};
            ::epoll_ctl(m_ep, EPOLL_CTL_DEL, fd, &ev); // ignore errors: fd may be gone
         }

         void wait(std::vector<ReadyEvent>& out, int timeoutMs) override
         {
            epoll_event events[256];
            int n = ::epoll_wait(m_ep, events, 256, timeoutMs);
            if (n < 0) {
               if (errno == EINTR)
                  return;
               throwErrno("epoll_wait");
            }
            for (int i = 0; i < n; ++i) {
               unsigned ev = NoEvent;
               if (events[i].events & (EPOLLIN | EPOLLHUP | EPOLLRDHUP))
                  ev |= ReadEvent;
               if (events[i].events & EPOLLOUT)
                  ev |= WriteEvent;
               out.push_back(ReadyEvent{events[i].data.fd, ev, (events[i].events & EPOLLERR) != 0});
            }
         }

         const char* name() const override { return "epoll"; }

      private:
         void control(int op, int fd, unsigned events)
         {
            epoll_event ev{};
            ev.data.fd = fd;
            if (events & ReadEvent)
               ev.events |= EPOLLIN | EPOLLRDHUP;
            if (events & WriteEvent)
               ev.events |= EPOLLOUT;
            if (::epoll_ctl(m_ep, op, fd, &ev) < 0)
               throwErrno("epoll_ctl");
         }

         int m_ep;
      };
#endif
   }

   bool isBackendAvailable(Backend backend)
   {
      switch (backend) {
      case Backend::Default:
      case Backend::Poll:
         return true;
      case Backend::Kqueue:
#ifdef NANOGEAR_HAVE_KQUEUE
         return true;
#else
         return false;
#endif
      case Backend::Epoll:
#ifdef NANOGEAR_HAVE_EPOLL
         return true;
#else
         return false;
#endif
      }
      return false;
   }

   std::unique_ptr<Demultiplexer> makeDemultiplexer(Backend backend)
   {
      if (backend == Backend::Default) {
#if defined(NANOGEAR_HAVE_KQUEUE)
         backend = Backend::Kqueue;
#elif defined(NANOGEAR_HAVE_EPOLL)
         backend = Backend::Epoll;
#else
         backend = Backend::Poll;
#endif
      }

      switch (backend) {
      case Backend::Poll:
         return std::make_unique<PollDemultiplexer>();
#ifdef NANOGEAR_HAVE_KQUEUE
      case Backend::Kqueue:
         return std::make_unique<KqueueDemultiplexer>();
#endif
#ifdef NANOGEAR_HAVE_EPOLL
      case Backend::Epoll:
         return std::make_unique<EpollDemultiplexer>();
#endif
      default:
         throw std::invalid_argument("demultiplexer backend not available on this platform");
      }
   }
}
