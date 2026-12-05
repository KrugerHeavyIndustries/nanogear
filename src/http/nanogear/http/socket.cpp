/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/socket.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <system_error>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nanogear::http
{
   namespace
   {
      [[noreturn]] void throwErrno(const std::string& what)
      {
         throw std::system_error(errno, std::generic_category(), what);
      }
   }

   void Socket::close()
   {
      if (m_fd >= 0) {
         ::close(m_fd);
         m_fd = -1;
      }
   }

   void setNonBlocking(int fd)
   {
      int flags = ::fcntl(fd, F_GETFL, 0);
      if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
         throwErrno("fcntl(O_NONBLOCK)");
   }

   void setCloseOnExec(int fd)
   {
      int flags = ::fcntl(fd, F_GETFD, 0);
      if (flags < 0 || ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0)
         throwErrno("fcntl(FD_CLOEXEC)");
   }

   void disableSigPipe(int fd)
   {
#ifdef SO_NOSIGPIPE
      int one = 1;
      ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
      (void)fd;
#endif
   }

   ssize_t sendNoSignal(int fd, const void* data, std::size_t len)
   {
#ifdef MSG_NOSIGNAL
      return ::send(fd, data, len, MSG_NOSIGNAL);
#else
      return ::send(fd, data, len, 0); // relies on SO_NOSIGPIPE
#endif
   }

   Socket listenTcp(const std::string& host, int port, int backlog)
   {
      addrinfo hints{};
      hints.ai_family = AF_UNSPEC;
      hints.ai_socktype = SOCK_STREAM;
      hints.ai_flags = AI_PASSIVE | AI_NUMERICSERV;

      const char* node = host.empty() ? nullptr : host.c_str();
      std::string service = std::to_string(port);

      addrinfo* result = nullptr;
      int rc = ::getaddrinfo(node, service.c_str(), &hints, &result);
      if (rc != 0)
         throw std::system_error(EINVAL, std::generic_category(),
                                 "getaddrinfo(" + host + "): " + ::gai_strerror(rc));

      int lastErrno = 0;
      Socket sock;
      for (addrinfo* ai = result; ai != nullptr; ai = ai->ai_next) {
         Socket candidate(::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol));
         if (!candidate.isValid()) {
            lastErrno = errno;
            continue;
         }
         int one = 1;
         ::setsockopt(candidate.fd(), SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
         if (::bind(candidate.fd(), ai->ai_addr, ai->ai_addrlen) == 0 &&
             ::listen(candidate.fd(), backlog) == 0) {
            sock = std::move(candidate);
            break;
         }
         lastErrno = errno;
      }
      ::freeaddrinfo(result);

      if (!sock.isValid()) {
         errno = lastErrno;
         throwErrno("bind/listen on " + (host.empty() ? std::string("*") : host) + ":" + service);
      }

      setNonBlocking(sock.fd());
      setCloseOnExec(sock.fd());
      return sock;
   }

   int localPort(int fd)
   {
      sockaddr_storage addr{};
      socklen_t len = sizeof(addr);
      if (::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) < 0)
         return -1;
      if (addr.ss_family == AF_INET)
         return ntohs(reinterpret_cast<sockaddr_in*>(&addr)->sin_port);
      if (addr.ss_family == AF_INET6)
         return ntohs(reinterpret_cast<sockaddr_in6*>(&addr)->sin6_port);
      return -1;
   }
}
