/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_SOCKET_H
#define NANOGEAR_HTTP_SOCKET_H

#include <cstddef>
#include <string>

#include <sys/types.h>

namespace nanogear::http
{
   /*!
    * \class Socket
    * \brief Move-only RAII owner of a file descriptor.
    */
   class Socket
   {
   public:
      Socket() = default;
      explicit Socket(int fd) : m_fd(fd) {}
      ~Socket() { close(); }

      Socket(Socket&& other) noexcept : m_fd(other.release()) {}
      Socket& operator=(Socket&& other) noexcept
      {
         if (this != &other) {
            close();
            m_fd = other.release();
         }
         return *this;
      }

      Socket(const Socket&) = delete;
      Socket& operator=(const Socket&) = delete;

      int fd() const { return m_fd; }
      bool isValid() const { return m_fd >= 0; }

      int release()
      {
         int fd = m_fd;
         m_fd = -1;
         return fd;
      }

      void close();

   private:
      int m_fd = -1;
   };

   /*! \throws std::system_error */
   void setNonBlocking(int fd);

   /*! \throws std::system_error */
   void setCloseOnExec(int fd);

   /*! Disable SIGPIPE for writes on fd where the platform supports it per-socket. */
   void disableSigPipe(int fd);

   /*! send(2) that never raises SIGPIPE. */
   ssize_t sendNoSignal(int fd, const void* data, std::size_t len);

   /*!
    * Create a non-blocking listening TCP socket bound to host:port.
    * An empty host or "0.0.0.0" binds all IPv4 interfaces, "::" all IPv6 ones.
    * Port 0 picks an ephemeral port (see localPort()).
    * \throws std::system_error
    */
   Socket listenTcp(const std::string& host, int port, int backlog);

   /*! \return the local port a socket is bound to, or -1 */
   int localPort(int fd);
}

#endif
