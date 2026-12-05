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

#include <nanogear/server.h>

#include <nanogear/http/acceptor.h>
#include <nanogear/http/httpconnection.h>
#include <nanogear/http/reactor.h>
#include <nanogear/http/threadpool.h>

namespace nanogear::http
{
   struct ServerOptions
   {
      std::string host = "0.0.0.0"; //!< "::" for IPv6, "127.0.0.1" for loopback only
      int backlog = 128;
      Backend backend = Backend::Default;
      ConnectionOptions connection;

      /*!
       * Number of worker threads that run request handlers. 0 (the default)
       * runs handlers inline on the reactor thread. Anything else requires
       * handlers - Application::createRoot() and the resources it creates -
       * to be thread-safe. std::thread::hardware_concurrency() is a sensible
       * starting point for CPU bound handlers; use more for blocking I/O.
       */
      std::size_t workerThreads = 0;

      /*!
       * Requests allowed to wait for a free worker before new ones are
       * answered with 503 Service Unavailable. 0 = unbounded.
       */
      std::size_t maxQueuedRequests = 1024;
   };

   /*!
    * \class HttpServer
    * \brief Native, reactor based HTTP/1.1 server connector.
    *
    * Runs a single-threaded Reactor: one Acceptor for the listening socket and
    * one HttpConnection per client. All socket I/O happens on the reactor
    * thread. Request handlers run either inline on that thread or, when
    * ServerOptions::workerThreads > 0, on a ThreadPool. By default requests
    * are dispatched to Application::instance()->createRoot().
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

      /*!
       * Replace the default Application dispatcher (e.g. for embedding or
       * tests). Call before start(). Must be thread-safe if workers are used.
       */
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

      /*! \return the worker pool, or nullptr when handlers run inline */
      ThreadPool* threadPool() { return m_pool.get(); }

   private:
      void onConnection(Socket client);
      void onClosed(std::uint64_t id);
      void closeAll();
      void scheduleOverloadReport();

      ServerOptions m_options;
      Reactor m_reactor;
      RequestHandler m_handler;
      // Declared after the reactor and handler that worker tasks reference, so
      // it is destroyed (and its threads joined) before them.
      std::unique_ptr<ThreadPool> m_pool;
      std::unique_ptr<Acceptor> m_acceptor;
      std::unordered_map<std::uint64_t, std::unique_ptr<HttpConnection>> m_connections;
      std::uint64_t m_nextConnectionId = 1;
      bool m_closingAll = false;
      Reactor::TimerId m_overloadTimer = 0;
      std::uint64_t m_reportedRejections = 0;
   };

   /*! Convenience factory for Application::setServer(). */
   inline HttpServer* HttpServer_Create(int port = 8080, std::size_t workerThreads = 0)
   {
      ServerOptions options;
      options.workerThreads = workerThreads;
      return new HttpServer(port, options);
   }
}

#endif
