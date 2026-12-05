/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/httpparser.h>

#include <algorithm>
#include <cctype>
#include <limits>
#include <vector>

namespace nanogear::http
{
   namespace
   {
      // RFC 9110 §5.6.2 tchar
      bool isTokenChar(unsigned char c)
      {
         if (std::isalnum(c))
            return true;
         switch (c) {
         case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
         case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
            return true;
         default:
            return false;
         }
      }

      bool isToken(std::string_view s)
      {
         return !s.empty() && std::all_of(s.begin(), s.end(),
                                          [](char c) { return isTokenChar(static_cast<unsigned char>(c)); });
      }

      std::string_view trimOws(std::string_view s)
      {
         while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.remove_prefix(1);
         while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            s.remove_suffix(1);
         return s;
      }

      std::vector<std::string_view> splitList(std::string_view s)
      {
         std::vector<std::string_view> out;
         while (true) {
            size_t comma = s.find(',');
            std::string_view item = trimOws(s.substr(0, comma));
            if (!item.empty())
               out.push_back(item);
            if (comma == std::string_view::npos)
               break;
            s.remove_prefix(comma + 1);
         }
         return out;
      }

      bool parseDecimal(std::string_view s, std::size_t& out)
      {
         if (s.empty())
            return false;
         std::size_t v = 0;
         for (char c : s) {
            if (c < '0' || c > '9')
               return false;
            std::size_t d = static_cast<std::size_t>(c - '0');
            if (v > (std::numeric_limits<std::size_t>::max() - d) / 10)
               return false;
            v = v * 10 + d;
         }
         out = v;
         return true;
      }

      bool startsWithIgnoreCase(std::string_view s, std::string_view prefix)
      {
         return s.size() >= prefix.size() && equalsIgnoreCase(s.substr(0, prefix.size()), prefix);
      }
   }

   HttpRequestParser::Result HttpRequestParser::fail(int status, const char* message)
   {
      m_state = State::Error;
      m_errorStatus = status;
      m_errorMessage = message;
      return Result::Error;
   }

   void HttpRequestParser::reset()
   {
      m_state = State::RequestLine;
      m_request = HttpRequest();
      m_headerBytes = 0;
      m_headerCount = 0;
      m_remaining = 0;
      m_errorStatus = 0;
      m_errorMessage.clear();
   }

   HttpRequest HttpRequestParser::takeRequest()
   {
      HttpRequest r = std::move(m_request);
      reset();
      return r;
   }

   bool HttpRequestParser::headersComplete() const
   {
      return m_state != State::RequestLine && m_state != State::Headers && m_state != State::Error;
   }

   bool HttpRequestParser::expectsContinue() const
   {
      bool awaitingBody = (m_state == State::Body && m_remaining > 0) || m_state == State::ChunkSize;
      return awaitingBody && m_request.versionMinor >= 1 &&
             headerHasToken(m_request.headers, "Expect", "100-continue");
   }

   HttpRequestParser::Result HttpRequestParser::parse(std::string_view data, std::size_t& consumed)
   {
      consumed = 0;
      if (m_state == State::Error)
         return Result::Error;
      if (m_state == State::Complete)
         return Result::Complete;

      while (consumed < data.size() || m_state == State::Complete) {
         if (m_state == State::Complete)
            return Result::Complete;

         std::string_view rest = data.substr(consumed);

         // --- body bytes (not line oriented) ---
         if (m_state == State::Body || m_state == State::ChunkData) {
            std::size_t n = std::min(m_remaining, rest.size());
            m_request.body.append(rest.data(), n);
            consumed += n;
            m_remaining -= n;
            if (m_remaining == 0)
               m_state = (m_state == State::Body) ? State::Complete : State::ChunkDataEnd;
            continue;
         }

         // --- line oriented states ---
         size_t nl = rest.find('\n');
         bool inHead = m_state == State::RequestLine || m_state == State::Headers;
         bool inTrailers = m_state == State::Trailers;

         if (nl == std::string_view::npos) {
            // Bound memory for a line that never ends.
            if (m_state == State::RequestLine && rest.size() > m_limits.maxRequestLine)
               return fail(414, "request line too long");
            if ((inHead || inTrailers) && m_headerBytes + rest.size() > m_limits.maxHeaderBytes)
               return fail(431, "header section too large");
            if ((m_state == State::ChunkSize || m_state == State::ChunkDataEnd) && rest.size() > 1024)
               return fail(400, "chunk size line too long");
            return Result::NeedMore;
         }

         std::string_view line = rest.substr(0, nl);
         if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
         consumed += nl + 1;

         if (inHead || inTrailers) {
            m_headerBytes += nl + 1;
            if (m_headerBytes > m_limits.maxHeaderBytes)
               return fail(431, "header section too large");
         }

         switch (m_state) {
         case State::RequestLine:
            if (line.empty())
               break; // RFC 9112 §2.2: ignore empty lines before the request line
            if (line.size() > m_limits.maxRequestLine)
               return fail(414, "request line too long");
            if (!parseRequestLine(line))
               return Result::Error;
            m_state = State::Headers;
            break;

         case State::Headers:
            if (line.empty()) {
               if (!finishHeaders())
                  return Result::Error;
            } else if (!parseHeaderLine(line, false)) {
               return Result::Error;
            }
            break;

         case State::ChunkSize:
            if (!parseChunkSize(line))
               return Result::Error;
            break;

         case State::ChunkDataEnd:
            if (!line.empty())
               return fail(400, "missing CRLF after chunk data");
            m_state = State::ChunkSize;
            break;

         case State::Trailers:
            if (line.empty())
               m_state = State::Complete;
            else if (!parseHeaderLine(line, true))
               return Result::Error;
            break;

         default:
            break;
         }

         if (m_state == State::Error)
            return Result::Error;
      }

      return m_state == State::Complete ? Result::Complete : Result::NeedMore;
   }

   bool HttpRequestParser::parseRequestLine(std::string_view line)
   {
      size_t sp1 = line.find(' ');
      size_t sp2 = sp1 == std::string_view::npos ? sp1 : line.find(' ', sp1 + 1);
      if (sp1 == std::string_view::npos || sp2 == std::string_view::npos ||
          line.find(' ', sp2 + 1) != std::string_view::npos) {
         fail(400, "malformed request line");
         return false;
      }

      std::string_view method = line.substr(0, sp1);
      std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
      std::string_view version = line.substr(sp2 + 1);

      if (!isToken(method)) {
         fail(400, "invalid method");
         return false;
      }

      if (version.size() != 8 || version.substr(0, 5) != "HTTP/" || !std::isdigit((unsigned char)version[5]) ||
          version[6] != '.' || !std::isdigit((unsigned char)version[7])) {
         fail(400, "malformed HTTP version");
         return false;
      }
      int major = version[5] - '0';
      int minor = version[7] - '0';
      if (major != 1) {
         fail(505, "unsupported HTTP version");
         return false;
      }

      if (target.empty() || std::any_of(target.begin(), target.end(), [](char c) {
             unsigned char u = static_cast<unsigned char>(c);
             return u <= 0x20 || u == 0x7f;
          })) {
         fail(400, "invalid request target");
         return false;
      }

      // Reduce absolute-form (RFC 9112 §3.2.2) to origin-form.
      std::string_view pathAndQuery = target;
      if (target != "*" && target.front() != '/') {
         size_t schemeEnd = std::string_view::npos;
         if (startsWithIgnoreCase(target, "http://"))
            schemeEnd = 7;
         else if (startsWithIgnoreCase(target, "https://"))
            schemeEnd = 8;
         if (schemeEnd == std::string_view::npos) {
            fail(400, "invalid request target");
            return false;
         }
         size_t slash = target.find_first_of("/?", schemeEnd);
         pathAndQuery = slash == std::string_view::npos ? std::string_view("/") : target.substr(slash);
      }

      size_t hash = pathAndQuery.find('#');
      if (hash != std::string_view::npos)
         pathAndQuery = pathAndQuery.substr(0, hash);

      size_t q = pathAndQuery.find('?');
      std::string_view path = pathAndQuery.substr(0, q);
      m_request.method.assign(method);
      m_request.target.assign(target);
      m_request.path = path.empty() ? std::string("/") : std::string(path);
      m_request.query = q == std::string_view::npos ? std::string() : std::string(pathAndQuery.substr(q + 1));
      m_request.versionMajor = major;
      m_request.versionMinor = minor;
      return true;
   }

   bool HttpRequestParser::parseHeaderLine(std::string_view line, bool trailer)
   {
      if (line.front() == ' ' || line.front() == '\t') {
         fail(400, "obsolete line folding not supported");
         return false;
      }
      size_t colon = line.find(':');
      if (colon == std::string_view::npos) {
         fail(400, "malformed header line");
         return false;
      }
      std::string_view name = line.substr(0, colon);
      if (!isToken(name)) {
         // Also catches "Name : value" (whitespace before colon, RFC 9112 §5.1).
         fail(400, "invalid header name");
         return false;
      }
      std::string_view value = trimOws(line.substr(colon + 1));
      if (std::any_of(value.begin(), value.end(), [](char c) {
             unsigned char u = static_cast<unsigned char>(c);
             return (u < 0x20 && u != '\t') || u == 0x7f;
          })) {
         fail(400, "invalid character in header value");
         return false;
      }

      if (++m_headerCount > m_limits.maxHeaderCount) {
         fail(431, "too many header fields");
         return false;
      }

      // Trailer fields are validated but discarded: letting them override
      // already-processed headers would invite smuggling.
      if (!trailer)
         m_request.headers.emplace(std::string(name), std::string(value));
      return true;
   }

   bool HttpRequestParser::finishHeaders()
   {
      const Headers& h = m_request.headers;

      if (m_request.versionMinor >= 1 && h.count("Host") != 1) {
         fail(400, "HTTP/1.1 requests require exactly one Host header");
         return false;
      }

      bool hasTE = h.count("Transfer-Encoding") > 0;
      bool hasCL = h.count("Content-Length") > 0;

      if (hasTE) {
         if (hasCL) {
            fail(400, "both Transfer-Encoding and Content-Length present");
            return false;
         }
         if (m_request.versionMinor == 0) {
            fail(400, "Transfer-Encoding not allowed in HTTP/1.0");
            return false;
         }
         std::vector<std::string_view> codings;
         auto range = h.equal_range("Transfer-Encoding");
         for (auto it = range.first; it != range.second; ++it)
            for (std::string_view c : splitList(it->second))
               codings.push_back(c);
         if (codings.empty() || !equalsIgnoreCase(codings.back(), "chunked")) {
            fail(400, "final transfer coding must be chunked");
            return false;
         }
         if (codings.size() != 1) {
            fail(501, "unsupported transfer coding");
            return false;
         }
         m_state = State::ChunkSize;
         return true;
      }

      if (hasCL) {
         std::size_t length = 0;
         bool first = true;
         auto range = h.equal_range("Content-Length");
         for (auto it = range.first; it != range.second; ++it) {
            std::vector<std::string_view> values = splitList(it->second);
            if (values.empty()) {
               fail(400, "invalid Content-Length");
               return false;
            }
            for (std::string_view v : values) {
               std::size_t n = 0;
               if (!parseDecimal(v, n) || (!first && n != length)) {
                  fail(400, "invalid Content-Length");
                  return false;
               }
               length = n;
               first = false;
            }
         }
         if (length > m_limits.maxBodyBytes) {
            fail(413, "request body too large");
            return false;
         }
         m_remaining = length;
         m_request.body.reserve(length);
         m_state = length == 0 ? State::Complete : State::Body;
         return true;
      }

      m_state = State::Complete;
      return true;
   }

   bool HttpRequestParser::parseChunkSize(std::string_view line)
   {
      size_t semi = line.find(';');
      std::string_view hex = trimOws(line.substr(0, semi));
      if (hex.empty() || hex.size() > 16) {
         fail(400, "invalid chunk size");
         return false;
      }
      std::size_t size = 0;
      for (char c : hex) {
         int d;
         if (c >= '0' && c <= '9')
            d = c - '0';
         else if (c >= 'a' && c <= 'f')
            d = c - 'a' + 10;
         else if (c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
         else {
            fail(400, "invalid chunk size");
            return false;
         }
         if (size > (std::numeric_limits<std::size_t>::max() >> 4)) {
            fail(413, "chunk too large");
            return false;
         }
         size = (size << 4) | static_cast<std::size_t>(d);
      }

      if (size == 0) {
         m_state = State::Trailers;
         return true;
      }
      if (size > m_limits.maxBodyBytes || m_request.body.size() + size > m_limits.maxBodyBytes) {
         fail(413, "request body too large");
         return false;
      }
      m_remaining = size;
      m_state = State::ChunkData;
      return true;
   }
}
