/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include "httpserver.h"
#include "resourceadapter.h"

#include <logger.h>

#include <csignal>
#include <vector>

namespace nanogear::http
{
   namespace
   {
      nanogear::Logger& httpLog = nanogear::Log::get("nanogear.http");
   }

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
      NG_LOG_INFO(httpLog) << "listening on " << m_options.host << ':' << port() << " (" << m_reactor.backendName()
                       << " backend, "
                       << (m_pool ? std::to_string(m_pool->threadCount()) + " worker threads"
                                  : std::string("handlers on the reactor thread"))
                       << ')';
      scheduleOverloadReport();
      m_reactor.run();
      if (m_overloadTimer) {
         m_reactor.cancelTimer(m_overloadTimer);
         m_overloadTimer = 0;
      }
      NG_LOG_INFO(httpLog) << "stopping: closing " << m_connections.size() << " connection(s)";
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

   void HttpServer::scheduleOverloadReport()
   {
      if (!m_pool)
         return;
      // One summary line per second at most, however many requests were shed.
      m_overloadTimer = m_reactor.scheduleTimer(std::chrono::seconds(1), [this] {
         std::uint64_t total = m_pool->rejectedCount();
         if (total != m_reportedRejections) {
            NG_LOG_WARN(httpLog) << "worker queue full: " << (total - m_reportedRejections)
                                 << " request(s) answered 503 in the last second (" << m_pool->threadCount()
                                 << " workers, at most " << m_options.maxQueuedRequests << " queued)";
            m_reportedRejections = total;
         }
         scheduleOverloadReport();
      });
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
