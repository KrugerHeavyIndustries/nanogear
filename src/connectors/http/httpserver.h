/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_HTTPSERVER_H
#define NANOGEAR_HTTP_HTTPSERVER_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include <server.h>

#include "acceptor.h"
#include "httpconnection.h"
#include "reactor.h"

namespace nanogear::http
{
   struct ServerOptions
   {
      std::string host = "0.0.0.0"; //!< "::" for IPv6, "127.0.0.1" for loopback only
      int backlog = 128;
      Backend backend = Backend::Default;
      ConnectionOptions connection;
   };

   /*!
    * \class HttpServer
    * \brief Native, reactor based HTTP/1.1 server connector.
    *
    * Runs a single-threaded Reactor: one Acceptor for the listening socket and
    * one HttpConnection per client. Requests are handled on the reactor thread;
    * by default they are dispatched to Application::instance()->createRoot().
    *
    * \code
    *   app.setServer(nanogear::http::HttpServer_Create(8080));
    *   return app.exec();
    * \endcode
    */
   class HttpServer : public ::Server
   {
   public:
      explicit HttpServer(int port = 8080, ServerOptions options = ServerOptions());
      ~HttpServer();

      /*! Replace the default Application dispatcher (e.g. for embedding or tests). */
      void setRequestHandler(RequestHandler handler) { m_handler = std::move(handler); }

      /*!
       * Bind and listen without running the loop. Afterwards port() reports
       * the actual port, which matters when constructed with port 0.
       * \throws std::system_error
       */
      void listen();

      /*! Listen (if not done yet) and run the event loop until stop(). */
      void start() override;

      /*! Stop the event loop and close all connections. Thread-safe. */
      void stop();

      Reactor& reactor() { return m_reactor; }

      std::size_t connectionCount() const { return m_connections.size(); }

   private:
      void onConnection(Socket client);
      void onClosed(std::uint64_t id);
      void closeAll();

      ServerOptions m_options;
      Reactor m_reactor;
      RequestHandler m_handler;
      std::unique_ptr<Acceptor> m_acceptor;
      std::unordered_map<std::uint64_t, std::unique_ptr<HttpConnection>> m_connections;
      std::uint64_t m_nextConnectionId = 1;
      bool m_closingAll = false;
   };

   /*! Factory mirroring the mongoose connector's HTTPServer_Create(). */
   inline HttpServer* HttpServer_Create(int port = 8080) { return new HttpServer(port); }
}

#endif
