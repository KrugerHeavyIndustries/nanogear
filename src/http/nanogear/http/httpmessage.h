/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_HTTPMESSAGE_H
#define NANOGEAR_HTTP_HTTPMESSAGE_H

#include <map>
#include <string>
#include <string_view>

namespace nanogear::http
{
   /*! Case-insensitive ordering for header field names (RFC 9110 §5.1). */
   struct CaseInsensitiveLess
   {
      using is_transparent = void;
      bool operator()(std::string_view a, std::string_view b) const;
   };

   bool equalsIgnoreCase(std::string_view a, std::string_view b);

   using Headers = std::multimap<std::string, std::string, CaseInsensitiveLess>;

   /*! \return the first value of header name, or an empty string if absent */
   const std::string& headerValue(const Headers& headers, std::string_view name);

   /*! \return true if a comma separated header contains token (case-insensitive) */
   bool headerHasToken(const Headers& headers, std::string_view name, std::string_view token);

   /*!
    * A parsed HTTP/1.x request.
    */
   struct HttpRequest
   {
      std::string method;   //!< e.g. "GET" (case preserved, methods are case-sensitive)
      std::string target;   //!< request-target exactly as sent
      std::string path;     //!< path component of the target, still percent-encoded
      std::string query;    //!< query component without the '?', still percent-encoded
      int versionMajor = 1;
      int versionMinor = 1;
      Headers headers;
      std::string body;     //!< de-chunked body

      const std::string& header(std::string_view name) const
      { return headerValue(headers, name); }

      /*! Persistent-connection semantics of RFC 9112 §9.3. */
      bool keepAlive() const;
   };

   /*!
    * An HTTP/1.x response ready to be serialised.
    */
   struct HttpResponse
   {
      int status = 200;
      std::string reason;   //!< empty: use the standard reason phrase
      Headers headers;
      std::string body;

      HttpResponse() = default;
      HttpResponse(int status, std::string body = std::string(),
                   std::string contentType = std::string());

      void setHeader(const std::string& name, const std::string& value);
      const std::string& header(std::string_view name) const
      { return headerValue(headers, name); }

      /*!
       * Serialise status line, headers and (unless suppressed) the body.
       * Content-Length is added automatically for statuses that permit a body.
       * \param includeBody false for responses to HEAD requests
       */
      std::string serialize(int versionMajor, int versionMinor, bool includeBody = true) const;
   };

   /*! \return the standard reason phrase for status, or "Unknown" */
   const char* reasonPhrase(int status);

   /*! \return true for 1xx, 204 and 304: responses that never carry a body */
   bool statusForbidsBody(int status);
}

#endif
