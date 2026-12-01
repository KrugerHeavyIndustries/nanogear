/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_HTTPCONNECTION_H
#define NANOGEAR_HTTP_HTTPCONNECTION_H

#include <chrono>
#include <functional>
#include <string>

#include "eventhandler.h"
#include "httpmessage.h"
#include "httpparser.h"
#include "reactor.h"
#include "socket.h"

namespace nanogear::http
{
   using RequestHandler = std::function<HttpResponse(const HttpRequest&)>;

   struct ConnectionOptions
   {
      HttpRequestParser::Limits limits;
      std::chrono::milliseconds idleTimeout{30000};   //!< close an idle keep-alive connection
      std::chrono::milliseconds lingerTimeout{2000};  //!< max time to drain input before closing
   };

   /*!
    * \class HttpConnection
    * \brief Event handler for one HTTP/1.x client connection.
    *
    * Reads and incrementally parses requests, invokes the RequestHandler
    * synchronously on the reactor thread and writes responses, handling
    * persistent connections, pipelining (responses in request order),
    * 100-continue, write backpressure and idle timeouts.
    *
    * Instances are owned by the HttpServer; when a connection closes it calls
    * the ClosedCallback, after which the owner must destroy it (deferred, as the
    * callback can run inside one of the connection's own methods).
    */
   class HttpConnection : public EventHandler
   {
   public:
      using ClosedCallback = std::function<void(HttpConnection*)>;

      HttpConnection(Reactor& reactor, Socket socket, const RequestHandler& handler,
                     const ConnectionOptions& options, ClosedCallback onClosed);
      ~HttpConnection() override;

      int handle() const override { return m_fd; }
      void handleRead() override;
      void handleWrite() override;
      void handleError() override { close(); }

      /*! Close immediately (idempotent). */
      void close();

      bool isClosed() const { return m_closed; }

   private:
      void processInput();
      void dispatch(HttpRequest request);
      void queueError(int status, const std::string& message);
      bool sendPending(); //!< false if the connection was closed
      void flush();
      void beginLingeringClose();
      void updateInterest();
      void armTimer(std::chrono::milliseconds timeout);
      bool hasPendingOutput() const { return m_outOffset < m_out.size(); }

      Reactor& m_reactor;
      Socket m_socket;
      int m_fd;
      const RequestHandler& m_handler;
      ConnectionOptions m_options;
      ClosedCallback m_onClosed;

      HttpRequestParser m_parser;
      std::string m_in;
      std::size_t m_inOffset = 0;
      std::string m_out;
      std::size_t m_outOffset = 0;

      unsigned m_interest = ReadEvent;
      Reactor::TimerId m_timer = 0;
      bool m_closed = false;
      bool m_peerClosed = false;      //!< read side reached EOF
      bool m_closeAfterWrite = false; //!< no more requests will be served
      bool m_lingering = false;       //!< write side shut down, draining input
      bool m_sentContinue = false;
   };
}

#endif
