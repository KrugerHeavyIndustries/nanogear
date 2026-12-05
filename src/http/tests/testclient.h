#ifndef NANOGEAR_HTTP_TESTS_TESTCLIENT_H
#define NANOGEAR_HTTP_TESTS_TESTCLIENT_H

#include <doctest/doctest.h>

#include <nanogear/http/httpmessage.h>
#include <nanogear/http/httpserver.h>

#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace testing
{
   using namespace nanogear::http;

   /*! Blocking HTTP client speaking raw bytes, for driving the server under test. */
   class Client
   {
   public:
      explicit Client(int port)
      {
         m_fd = ::socket(AF_INET, SOCK_STREAM, 0);
         REQUIRE(m_fd >= 0);
         timeval tv{5, 0};
         ::setsockopt(m_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#ifdef SO_NOSIGPIPE
         int one = 1;
         ::setsockopt(m_fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
         sockaddr_in addr{};
         addr.sin_family = AF_INET;
         addr.sin_port = htons(static_cast<uint16_t>(port));
         addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
         REQUIRE(::connect(m_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
      }

      ~Client() { if (m_fd >= 0) ::close(m_fd); }

      void send(const std::string& data)
      {
         size_t off = 0;
         while (off < data.size()) {
#ifdef MSG_NOSIGNAL
            ssize_t n = ::send(m_fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
#else
            ssize_t n = ::send(m_fd, data.data() + off, data.size() - off, 0);
#endif
            REQUIRE(n > 0);
            off += static_cast<size_t>(n);
         }
      }

      void shutdownWrite() { ::shutdown(m_fd, SHUT_WR); }

      struct Response
      {
         int status = 0;
         Headers headers;
         std::string body;
         const std::string& header(std::string_view n) const { return headerValue(headers, n); }
      };

      /*! Read one response. headRequest: the body is omitted despite Content-Length. */
      Response read(bool headRequest = false)
      {
         size_t end;
         while ((end = m_buf.find("\r\n\r\n")) == std::string::npos)
            if (!fill())
               throw std::runtime_error("connection closed before response headers");

         Response r;
         std::string head = m_buf.substr(0, end);
         m_buf.erase(0, end + 4);

         size_t lineEnd = head.find("\r\n");
         std::string statusLine = head.substr(0, lineEnd);
         REQUIRE(statusLine.rfind("HTTP/1.1 ", 0) == 0);
         r.status = std::stoi(statusLine.substr(9, 3));

         size_t pos = lineEnd == std::string::npos ? head.size() : lineEnd + 2;
         while (pos < head.size()) {
            size_t e = head.find("\r\n", pos);
            if (e == std::string::npos)
               e = head.size();
            std::string line = head.substr(pos, e - pos);
            size_t colon = line.find(':');
            r.headers.emplace(line.substr(0, colon), line.substr(colon + 2));
            pos = e + 2;
         }

         if (!headRequest && !r.header("Content-Length").empty()) {
            size_t len = std::stoul(r.header("Content-Length"));
            while (m_buf.size() < len)
               if (!fill())
                  throw std::runtime_error("connection closed mid-body");
            r.body = m_buf.substr(0, len);
            m_buf.erase(0, len);
         }
         return r;
      }

      /*! \return true if the server closed the connection (EOF with no further data). */
      bool closedByPeer()
      {
         if (!m_buf.empty())
            return false;
         char c;
         ssize_t n = ::recv(m_fd, &c, 1, 0);
         if (n > 0) {
            m_buf += c;
            return false;
         }
         return n == 0 || errno == ECONNRESET;
      }

   private:
      bool fill()
      {
         char buf[65536];
         ssize_t n = ::recv(m_fd, buf, sizeof(buf), 0);
         if (n <= 0)
            return false;
         m_buf.append(buf, static_cast<size_t>(n));
         return true;
      }

      int m_fd = -1;
      std::string m_buf;
   };

   /*! Runs an HttpServer on an ephemeral loopback port in a background thread. */
   class RunningServer
   {
   public:
      explicit RunningServer(RequestHandler handler, ServerOptions options = ServerOptions())
      {
         options.host = "127.0.0.1";
         m_server = std::make_unique<HttpServer>(0, options);
         if (handler)
            m_server->setRequestHandler(std::move(handler));
         m_server->listen();
         m_thread = std::thread([this] { m_server->start(); });
      }

      ~RunningServer()
      {
         m_server->stop();
         m_thread.join();
      }

      int port() const { return m_server->port(); }
      HttpServer& server() { return *m_server; }

   private:
      std::unique_ptr<HttpServer> m_server;
      std::thread m_thread;
   };

   inline std::string get(const std::string& path, const std::string& extra = std::string())
   {
      return "GET " + path + " HTTP/1.1\r\nHost: test\r\n" + extra + "\r\n";
   }
}

#endif
