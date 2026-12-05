/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/acceptor.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include <nanogear/logger.h>

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace nanogear::http
{
   namespace
   {
      nanogear::Logger& httpLog = nanogear::Log::get("nanogear.http");
   }

   Acceptor::Acceptor(Reactor& reactor, Socket listener, NewConnection onConnection) :
      m_reactor(reactor),
      m_listener(std::move(listener)),
      m_onConnection(std::move(onConnection))
   {
      m_reactor.registerHandler(this, ReadEvent);
   }

   Acceptor::~Acceptor()
   {
      if (m_resumeTimer)
         m_reactor.cancelTimer(m_resumeTimer);
      m_reactor.removeHandler(this);
   }

   void Acceptor::handleRead()
   {
      for (;;) {
         int fd = ::accept(m_listener.fd(), nullptr, nullptr);
         if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED)
               continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
               return;
            if (errno == EMFILE || errno == ENFILE || errno == ENOBUFS || errno == ENOMEM) {
               // Level-triggered readiness would spin: pause accepting for a bit.
               NG_LOG_ERROR(httpLog, "accept: {} (pausing new connections for 100ms)", std::strerror(errno));
               m_reactor.modifyHandler(this, NoEvent);
               m_resumeTimer = m_reactor.scheduleTimer(std::chrono::milliseconds(100), [this] {
                  m_resumeTimer = 0;
                  m_reactor.modifyHandler(this, ReadEvent);
               });
               return;
            }
            NG_LOG_ERROR(httpLog, "accept: {}", std::strerror(errno));
            return;
         }

         Socket client(fd);
         try {
            setNonBlocking(fd);
            setCloseOnExec(fd);
         } catch (const std::exception&) {
            continue; // drop this client
         }
         disableSigPipe(fd);
         int one = 1;
         ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

         m_onConnection(std::move(client));
      }
   }
}
