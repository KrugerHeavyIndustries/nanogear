/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include "httpconnection.h"

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <exception>

#include <logger.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nanogear::http
{
   namespace
   {
      constexpr std::size_t kReadChunk = 16 * 1024;
      constexpr std::size_t kMaxReadPerEvent = 256 * 1024; // fairness between connections

      nanogear::Logger& httpLog = nanogear::Log::get("nanogear.http");
      nanogear::Logger& accessLog = nanogear::Log::get("nanogear.http.access");

      std::string peerAddress(int fd)
      {
         sockaddr_storage addr{};
         socklen_t len = sizeof(addr);
         if (::getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &len) < 0)
            return "-";
         char buf[INET6_ADDRSTRLEN] = "-";
         if (addr.ss_family == AF_INET)
            ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&addr)->sin_addr, buf, sizeof(buf));
         else if (addr.ss_family == AF_INET6)
            ::inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6*>(&addr)->sin6_addr, buf, sizeof(buf));
         return buf;
      }

      std::string httpDate()
      {
         std::time_t now = std::time(nullptr);
         std::tm tm{};
         ::gmtime_r(&now, &tm);
         char buf[64];
         std::strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S GMT", &tm);
         return buf;
      }

      HttpResponse invokeHandler(const RequestHandler& handler, const HttpRequest& request)
      {
         try {
            return handler(request);
         } catch (const std::exception& e) {
            NG_LOG_ERROR(httpLog) << "unhandled exception in request handler for " << request.method << ' '
                              << request.target << ": " << e.what();
         } catch (...) {
            NG_LOG_ERROR(httpLog) << "unhandled non-standard exception in request handler for " << request.method
                              << ' ' << request.target;
         }
         return HttpResponse(500, "Internal Server Error\n", "text/plain");
      }
   }

   HttpConnection::HttpConnection(Reactor& reactor, Socket socket, const RequestHandler& handler,
                                  const ConnectionOptions& options, ClosedCallback onClosed,
                                  ThreadPool* pool) :
      m_reactor(reactor),
      m_socket(std::move(socket)),
      m_fd(m_socket.fd()),
      m_handler(handler),
      m_options(options),
      m_onClosed(std::move(onClosed)),
      m_pool(pool),
      m_peer(peerAddress(m_fd)),
      m_parser(options.limits)
   {
      m_reactor.registerHandler(this, m_interest);
      armTimer(m_options.idleTimeout);
      NG_LOG_DEBUG(httpLog) << "connection " << m_fd << " opened from " << m_peer;
   }

   HttpConnection::~HttpConnection()
   {
      if (!m_closed) {
         m_closed = true;
         if (m_timer)
            m_reactor.cancelTimer(m_timer);
         m_reactor.removeHandler(this);
      }
   }

   void HttpConnection::close()
   {
      if (m_closed)
         return;
      m_closed = true;
      if (m_timer) {
         m_reactor.cancelTimer(m_timer);
         m_timer = 0;
      }
      m_reactor.removeHandler(this); // must precede close(2)
      NG_LOG_DEBUG(httpLog) << "connection " << m_fd << " from " << m_peer << " closed";
      m_socket.close();
      if (m_onClosed)
         m_onClosed(this);
   }

   void HttpConnection::armTimer(std::chrono::milliseconds timeout)
   {
      if (m_timer)
         m_reactor.cancelTimer(m_timer);
      m_timer = m_reactor.scheduleTimer(timeout, [this] {
         m_timer = 0;
         close();
      });
   }

   void HttpConnection::handleRead()
   {
      if (m_closed)
         return;

      char buf[kReadChunk];
      std::size_t total = 0;
      while (total < kMaxReadPerEvent) {
         ssize_t n = ::recv(m_fd, buf, sizeof(buf), 0);
         if (n > 0) {
            total += static_cast<std::size_t>(n);
            if (!m_lingering && !m_closeAfterWrite)
               m_in.append(buf, static_cast<std::size_t>(n));
            continue;
         }
         if (n == 0) {
            m_peerClosed = true;
            break;
         }
         if (errno == EINTR)
            continue;
         if (errno == EAGAIN || errno == EWOULDBLOCK)
            break;
         close(); // ECONNRESET etc.
         return;
      }

      if (m_lingering) {
         if (m_peerClosed)
            close();
         return;
      }

      if (!m_closeAfterWrite && !m_inFlight)
         armTimer(m_options.idleTimeout);
      processInput();
   }

   void HttpConnection::handleWrite()
   {
      if (m_closed)
         return;
      flush();
      // Output drained: continue with any pipelined requests already buffered.
      if (!m_closed && !hasPendingOutput() && !m_closeAfterWrite && !m_inFlight)
         processInput();
   }

   void HttpConnection::processInput()
   {
      bool needMore = false;

      while (!m_closed && !m_closeAfterWrite && !m_inFlight) {
         // Stop parsing while a response can't be written out: this is our
         // backpressure (reading is also disabled, see updateInterest()).
         if (hasPendingOutput() && (!sendPending() || hasPendingOutput()))
            break;

         std::string_view pending(m_in.data() + m_inOffset, m_in.size() - m_inOffset);
         std::size_t consumed = 0;
         HttpRequestParser::Result r = m_parser.parse(pending, consumed);
         m_inOffset += consumed;

         if (r == HttpRequestParser::Result::NeedMore) {
            if (!m_sentContinue && m_parser.expectsContinue()) {
               m_out += "HTTP/1.1 100 Continue\r\n\r\n";
               m_sentContinue = true;
            }
            needMore = true;
            break;
         }
         if (r == HttpRequestParser::Result::Error) {
            NG_LOG_DEBUG(httpLog) << "rejecting request from " << m_peer << ": " << m_parser.errorStatus() << ' '
                              << m_parser.errorMessage();
            queueError(m_parser.errorStatus(), m_parser.errorMessage());
            break;
         }

         m_sentContinue = false;
         dispatch(m_parser.takeRequest());
      }

      // Compact the input buffer.
      if (m_inOffset > 0 && (m_inOffset == m_in.size() || m_inOffset > m_in.size() / 2)) {
         m_in.erase(0, m_inOffset);
         m_inOffset = 0;
      }

      // Peer finished sending and every complete request has been dispatched;
      // a truncated trailing request is dropped.
      if (m_peerClosed && needMore)
         m_closeAfterWrite = true;

      if (!m_closed)
         flush();
   }

   void HttpConnection::dispatch(HttpRequest request)
   {
      RequestInfo info{request.keepAlive(), request.versionMinor, request.method == "HEAD",
                       std::string(), std::string(), std::string(), std::string(),
                       std::chrono::steady_clock::now()};
      if (accessLog.enabled(nanogear::LogLevel::Info)) {
         info.method = request.method;
         info.target = request.target;
         info.referer = request.header("Referer");
         info.userAgent = request.header("User-Agent");
      }

      if (!m_pool) {
         queueResponse(info, invokeHandler(m_handler, request));
         return;
      }

      // Hand the request to a worker. Only values and objects that outlive the
      // pool (reactor, handler) are captured; `this` is used solely on the
      // reactor thread after checking the liveness token.
      Reactor& reactor = m_reactor;
      const RequestHandler& handler = m_handler;
      std::weak_ptr<char> alive = m_alive;
      HttpConnection* self = this;

      bool accepted = m_pool->trySubmit(
         [&reactor, &handler, alive, self, info, request = std::move(request)]() {
            HttpResponse response = invokeHandler(handler, request);
            reactor.post([alive, self, info, response = std::move(response)]() mutable {
               if (!alive.expired())
                  self->onHandlerComplete(info, std::move(response));
            });
         });

      if (!accepted) {
         HttpResponse busy(503, "Service Unavailable: server is overloaded\n", "text/plain");
         busy.setHeader("Retry-After", "1");
         queueResponse(info, std::move(busy));
         return;
      }

      // Neither read (backpressure: pipelined requests wait) nor time out
      // while the handler runs; see updateInterest().
      m_inFlight = true;
      if (m_timer) {
         m_reactor.cancelTimer(m_timer);
         m_timer = 0;
      }
   }

   void HttpConnection::onHandlerComplete(const RequestInfo& info, HttpResponse response)
   {
      m_inFlight = false;
      if (m_closed)
         return;
      queueResponse(info, std::move(response));
      if (!m_closeAfterWrite)
         armTimer(m_options.idleTimeout);
      // Writes the response and continues with any pipelined requests.
      processInput();
   }

   void HttpConnection::queueResponse(const RequestInfo& info, HttpResponse response)
   {
      bool keepAlive = info.keepAlive && !headerHasToken(response.headers, "Connection", "close");
      if (!keepAlive)
         response.setHeader("Connection", "close");
      else if (info.versionMinor == 0)
         response.setHeader("Connection", "keep-alive");
      else
         response.headers.erase("Connection");

      if (response.headers.find("Date") == response.headers.end())
         response.setHeader("Date", httpDate());

      m_out += response.serialize(1, 1, !info.head);
      logAccess(info, response.status,
                info.head || statusForbidsBody(response.status) ? 0 : response.body.size());

      if (!keepAlive)
         m_closeAfterWrite = true;
   }

   void HttpConnection::logAccess(const RequestInfo& info, int status, std::size_t bytes) const
   {
      if (!accessLog.enabled(nanogear::LogLevel::Info))
         return;
      double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - info.start).count();
      char duration[32];
      std::snprintf(duration, sizeof(duration), "%.3fms", ms);
      auto quoted = [](const std::string& s) { return s.empty() ? std::string("\"-\"") : '"' + s + '"'; };
      std::string request = info.method.empty()
                               ? std::string("-")
                               : info.method + ' ' + info.target + " HTTP/1." + std::to_string(info.versionMinor);
      // Combined Log Format fields (minus the timestamp, which every record has) plus the duration.
      NG_LOG_INFO(accessLog) << m_peer << " \"" << request << "\" " << status << ' ' << bytes << ' '
                             << quoted(info.referer) << ' ' << quoted(info.userAgent) << ' ' << duration;
   }

   void HttpConnection::queueError(int status, const std::string& message)
   {
      HttpResponse response(status, std::string(reasonPhrase(status)) + ": " + message + "\n", "text/plain");
      response.setHeader("Connection", "close");
      response.setHeader("Date", httpDate());
      m_out += response.serialize(1, 1, true);
      RequestInfo info{false, 1, false, std::string(), std::string(), std::string(), std::string(),
                       std::chrono::steady_clock::now()};
      logAccess(info, status, response.body.size());
      m_closeAfterWrite = true;
   }

   bool HttpConnection::sendPending()
   {
      while (hasPendingOutput()) {
         ssize_t n = sendNoSignal(m_fd, m_out.data() + m_outOffset, m_out.size() - m_outOffset);
         if (n > 0) {
            m_outOffset += static_cast<std::size_t>(n);
            continue;
         }
         if (n < 0 && errno == EINTR)
            continue;
         if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return true;
         close(); // EPIPE, ECONNRESET, ...
         return false;
      }
      m_out.clear();
      m_outOffset = 0;
      return true;
   }

   void HttpConnection::flush()
   {
      if (!sendPending())
         return;

      if (!hasPendingOutput()) {
         if (m_closeAfterWrite) {
            beginLingeringClose();
            return;
         }
      } else {
         armTimer(m_options.idleTimeout); // a slow reader is still making progress
      }
      updateInterest();
   }

   void HttpConnection::beginLingeringClose()
   {
      if (m_peerClosed) {
         close();
         return;
      }
      // Closing with unread input makes the kernel send RST, which can destroy
      // the response before the client reads it. Half-close and drain instead.
      ::shutdown(m_fd, SHUT_WR);
      m_lingering = true;
      m_in.clear();
      m_inOffset = 0;
      armTimer(m_options.lingerTimeout);
      updateInterest();
   }

   void HttpConnection::updateInterest()
   {
      if (m_closed)
         return;
      unsigned wanted;
      if (m_inFlight)
         wanted = NoEvent;
      else if (hasPendingOutput() && !m_lingering)
         wanted = WriteEvent;
      else
         wanted = ReadEvent;
      if (wanted != m_interest) {
         m_reactor.modifyHandler(this, wanted);
         m_interest = wanted;
      }
   }
}
