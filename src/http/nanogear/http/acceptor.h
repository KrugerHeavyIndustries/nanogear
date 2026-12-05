/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_ACCEPTOR_H
#define NANOGEAR_HTTP_ACCEPTOR_H

#include <functional>

#include <nanogear/http/eventhandler.h>
#include <nanogear/http/reactor.h>
#include <nanogear/http/socket.h>

namespace nanogear::http
{
   /*!
    * \class Acceptor
    * \brief Event handler for a listening socket.
    *
    * Accepts all pending connections whenever the listening socket is readable
    * and hands each (non-blocking) client socket to a callback. If the process
    * runs out of descriptors it stops accepting briefly rather than spinning.
    */
   class Acceptor : public EventHandler
   {
   public:
      using NewConnection = std::function<void(Socket client)>;

      Acceptor(Reactor& reactor, Socket listener, NewConnection onConnection);
      ~Acceptor() override;

      int handle() const override { return m_listener.fd(); }
      void handleRead() override;

      int port() const { return localPort(m_listener.fd()); }

   private:
      Reactor& m_reactor;
      Socket m_listener;
      NewConnection m_onConnection;
      Reactor::TimerId m_resumeTimer = 0;
   };
}

#endif
