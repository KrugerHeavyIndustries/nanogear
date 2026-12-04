/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include "httpserver.h"
#include "resourceadapter.h"

#include <csignal>
#include <vector>

namespace nanogear::http
{
   HttpServer::HttpServer(int port, ServerOptions options) :
      ::Server(port),
      m_options(std::move(options)),
      m_reactor(m_options.backend),
      m_handler(&dispatchToApplication)
   {
      if (m_options.workerThreads > 0)
         m_pool = std::make_unique<ThreadPool>(m_options.workerThreads, m_options.maxQueuedRequests);
   }

   HttpServer::~HttpServer()
   {
      closeAll();
      // Join workers before the reactor and handler they reference go away.
      // Completions they post afterwards find their connection gone and are dropped.
      if (m_pool)
         m_pool->shutdown();
   }

   void HttpServer::listen()
   {
      if (m_acceptor)
         return;
      Socket listener = listenTcp(m_options.host, port(), m_options.backlog);
      m_acceptor = std::make_unique<Acceptor>(m_reactor, std::move(listener),
                                              [this](Socket client) { onConnection(std::move(client)); });
      setPort(m_acceptor->port());
   }

   void HttpServer::start()
   {
#ifndef SO_NOSIGPIPE
#ifndef MSG_NOSIGNAL
      std::signal(SIGPIPE, SIG_IGN);
#endif
#endif
      listen();
      m_reactor.run();
      closeAll();
   }

   void HttpServer::stop()
   {
      m_reactor.stop();
   }

   void HttpServer::onConnection(Socket client)
   {
      // Keyed by a never-reused id so a stale deferred erase can't hit a newer connection.
      std::uint64_t id = m_nextConnectionId++;
      auto connection = std::make_unique<HttpConnection>(
         m_reactor, std::move(client), m_handler, m_options.connection,
         [this, id](HttpConnection*) { onClosed(id); }, m_pool.get());
      m_connections.emplace(id, std::move(connection));
   }

   void HttpServer::onClosed(std::uint64_t id)
   {
      if (m_closingAll)
         return; // closeAll() owns the teardown
      // Called from inside the connection: destroy it once the stack unwinds.
      m_reactor.post([this, id] { m_connections.erase(id); });
   }

   void HttpServer::closeAll()
   {
      m_closingAll = true;
      std::vector<std::unique_ptr<HttpConnection>> doomed;
      for (auto& entry : m_connections)
         doomed.push_back(std::move(entry.second));
      m_connections.clear();
      for (auto& c : doomed)
         c->close();
      doomed.clear();
      m_acceptor.reset();
      m_closingAll = false;
   }
}
