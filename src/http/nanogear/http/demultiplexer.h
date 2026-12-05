/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_DEMULTIPLEXER_H
#define NANOGEAR_HTTP_DEMULTIPLEXER_H

#include <memory>
#include <vector>

namespace nanogear::http
{
   /*! A readiness notification produced by Demultiplexer::wait(). */
   struct ReadyEvent
   {
      int fd;
      unsigned events; //!< mask of nanogear::http::Event
      bool error;      //!< error or hang-up reported for fd
   };

   /*!
    * \class Demultiplexer
    * \brief The "synchronous event demultiplexer" participant of the reactor pattern.
    *
    * Thin, level-triggered abstraction over the operating system readiness API.
    */
   class Demultiplexer
   {
   public:
      virtual ~Demultiplexer() = default;

      virtual void add(int fd, unsigned events) = 0;
      virtual void modify(int fd, unsigned events) = 0;
      virtual void remove(int fd) = 0;

      /*!
       * Block for at most timeoutMs milliseconds (-1 = forever) and append the
       * ready descriptors to out. An interrupted wait returns no events.
       */
      virtual void wait(std::vector<ReadyEvent>& out, int timeoutMs) = 0;

      virtual const char* name() const = 0;
   };

   enum class Backend
   {
      Default, //!< best available: kqueue on BSD/macOS, epoll on Linux, else poll
      Poll,
      Kqueue,
      Epoll
   };

   /*! \return true if the backend is compiled in on this platform */
   bool isBackendAvailable(Backend backend);

   /*! \throws std::system_error on failure, std::invalid_argument if unavailable */
   std::unique_ptr<Demultiplexer> makeDemultiplexer(Backend backend = Backend::Default);
}

#endif
