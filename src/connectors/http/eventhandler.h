/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_EVENTHANDLER_H
#define NANOGEAR_HTTP_EVENTHANDLER_H

namespace nanogear::http
{
   /*!
    * Bit mask of the I/O events an EventHandler is interested in.
    */
   enum Event : unsigned
   {
      NoEvent    = 0,
      ReadEvent  = 1 << 0,
      WriteEvent = 1 << 1
   };

   /*!
    * \class EventHandler
    * \brief The "concrete event handler" participant of the reactor pattern.
    *
    * An EventHandler owns a file descriptor (its handle) and is called back by
    * the Reactor when that handle becomes ready. Handlers are registered with,
    * but never owned by, the Reactor.
    */
   class EventHandler
   {
   public:
      virtual ~EventHandler() = default;

      /*! \return the file descriptor this handler is bound to */
      virtual int handle() const = 0;

      /*! Called when the handle is readable (or a peer has closed). */
      virtual void handleRead() {}

      /*! Called when the handle is writable. */
      virtual void handleWrite() {}

      /*! Called when the demultiplexer reports an error/hang-up on the handle. */
      virtual void handleError() {}
   };
}

#endif
