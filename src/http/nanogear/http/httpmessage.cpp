/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/httpmessage.h>

#include <algorithm>
#include <cctype>

namespace nanogear::http
{
   namespace
   {
      inline unsigned char lower(char c)
      {
         return static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
      }

      std::string_view trim(std::string_view s)
      {
         while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.remove_prefix(1);
         while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            s.remove_suffix(1);
         return s;
      }
   }

   bool CaseInsensitiveLess::operator()(std::string_view a, std::string_view b) const
   {
      return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                          [](char x, char y) { return lower(x) < lower(y); });
   }

   bool equalsIgnoreCase(std::string_view a, std::string_view b)
   {
      return a.size() == b.size() &&
             std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
   }

   const std::string& headerValue(const Headers& headers, std::string_view name)
   {
      static const std::string empty;
      auto it = headers.find(name);
      return it == headers.end() ? empty : it->second;
   }

   bool headerHasToken(const Headers& headers, std::string_view name, std::string_view token)
   {
      auto range = headers.equal_range(name);
      for (auto it = range.first; it != range.second; ++it) {
         std::string_view v = it->second;
         while (!v.empty()) {
            size_t comma = v.find(',');
            if (equalsIgnoreCase(trim(v.substr(0, comma)), token))
               return true;
            if (comma == std::string_view::npos)
               break;
            v.remove_prefix(comma + 1);
         }
      }
      return false;
   }

   bool HttpRequest::keepAlive() const
   {
      if (headerHasToken(headers, "Connection", "close"))
         return false;
      if (versionMajor == 1 && versionMinor == 0)
         return headerHasToken(headers, "Connection", "keep-alive");
      return true;
   }

   HttpResponse::HttpResponse(int status_, std::string body_, std::string contentType) :
      status(status_), body(std::move(body_))
   {
      if (!contentType.empty())
         setHeader("Content-Type", contentType);
   }

   void HttpResponse::setHeader(const std::string& name, const std::string& value)
   {
      headers.erase(name);
      headers.emplace(name, value);
   }

   bool statusForbidsBody(int status)
   {
      return (status >= 100 && status < 200) || status == 204 || status == 304;
   }

   std::string HttpResponse::serialize(int versionMajor, int versionMinor, bool includeBody) const
   {
      std::string out;
      out.reserve(256 + (includeBody ? body.size() : 0));

      out += "HTTP/";
      out += std::to_string(versionMajor);
      out += '.';
      out += std::to_string(versionMinor);
      out += ' ';
      out += std::to_string(status);
      out += ' ';
      out += reason.empty() ? reasonPhrase(status) : reason;
      out += "\r\n";

      bool noBody = statusForbidsBody(status);
      for (const auto& h : headers) {
         if (equalsIgnoreCase(h.first, "Content-Length"))
            continue; // always computed from body below
         // Guard against header injection from application-supplied values.
         if (h.first.find_first_of("\r\n:") != std::string::npos ||
             h.second.find_first_of("\r\n") != std::string::npos)
            continue;
         out += h.first;
         out += ": ";
         out += h.second;
         out += "\r\n";
      }
      if (!noBody) {
         out += "Content-Length: ";
         out += std::to_string(body.size());
         out += "\r\n";
      }
      out += "\r\n";

      if (includeBody && !noBody)
         out += body;
      return out;
   }

   const char* reasonPhrase(int status)
   {
      switch (status) {
      case 100: return "Continue";
      case 101: return "Switching Protocols";
      case 200: return "OK";
      case 201: return "Created";
      case 202: return "Accepted";
      case 203: return "Non-Authoritative Information";
      case 204: return "No Content";
      case 205: return "Reset Content";
      case 206: return "Partial Content";
      case 300: return "Multiple Choices";
      case 301: return "Moved Permanently";
      case 302: return "Found";
      case 303: return "See Other";
      case 304: return "Not Modified";
      case 307: return "Temporary Redirect";
      case 308: return "Permanent Redirect";
      case 400: return "Bad Request";
      case 401: return "Unauthorized";
      case 403: return "Forbidden";
      case 404: return "Not Found";
      case 405: return "Method Not Allowed";
      case 406: return "Not Acceptable";
      case 408: return "Request Timeout";
      case 409: return "Conflict";
      case 410: return "Gone";
      case 411: return "Length Required";
      case 412: return "Precondition Failed";
      case 413: return "Content Too Large";
      case 414: return "URI Too Long";
      case 415: return "Unsupported Media Type";
      case 417: return "Expectation Failed";
      case 422: return "Unprocessable Content";
      case 431: return "Request Header Fields Too Large";
      case 500: return "Internal Server Error";
      case 501: return "Not Implemented";
      case 502: return "Bad Gateway";
      case 503: return "Service Unavailable";
      case 504: return "Gateway Timeout";
      case 505: return "HTTP Version Not Supported";
      default:  return "Unknown";
      }
   }
}
