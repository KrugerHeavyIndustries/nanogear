/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/http/resourceadapter.h>

#include <cstdlib>
#include <memory>

#include <nanogear/application.h>
#include <nanogear/clientinfo.h>
#include <nanogear/datetimeformat.h>
#include <nanogear/datetimeformatter.h>
#include <nanogear/method.h>
#include <nanogear/representation.h>
#include <nanogear/request.h>
#include <nanogear/resource.h>
#include <nanogear/response.h>
#include <nanogear/status.h>

namespace nanogear::http
{
   namespace
   {
      int hexValue(char c)
      {
         if (c >= '0' && c <= '9') return c - '0';
         if (c >= 'a' && c <= 'f') return c - 'a' + 10;
         if (c >= 'A' && c <= 'F') return c - 'A' + 10;
         return -1;
      }

      std::string_view trim(std::string_view s)
      {
         while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.remove_prefix(1);
         while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            s.remove_suffix(1);
         return s;
      }

      /*
       * Split "a;q=0.5, b, c;level=1" into (value, quality) pairs.
       * Empty items are skipped; a missing or malformed q defaults to 1.
       */
      template <typename F>
      void forEachPreference(std::string_view header, F&& f)
      {
         while (!header.empty()) {
            size_t comma = header.find(',');
            std::string_view item = trim(header.substr(0, comma));
            header = comma == std::string_view::npos ? std::string_view() : header.substr(comma + 1);
            if (item.empty())
               continue;

            float quality = 1.0f;
            size_t semi = item.find(';');
            std::string_view value = trim(item.substr(0, semi));
            while (semi != std::string_view::npos) {
               std::string_view params = item.substr(semi + 1);
               semi = params.find(';');
               std::string_view param = trim(params.substr(0, semi));
               if (param.size() > 2 && (param[0] == 'q' || param[0] == 'Q') && param[1] == '=') {
                  std::string q(param.substr(2));
                  char* end = nullptr;
                  float v = std::strtof(q.c_str(), &end);
                  if (end != q.c_str())
                     quality = v;
               }
               item = params;
            }
            if (!value.empty())
               f(std::string(value), quality);
         }
      }

      std::string toString(const ByteArray& bytes)
      {
         return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
      }
   }

   std::string percentDecode(std::string_view s, bool plusAsSpace)
   {
      std::string out;
      out.reserve(s.size());
      for (size_t i = 0; i < s.size(); ++i) {
         char c = s[i];
         if (c == '%' && i + 2 < s.size()) {
            int hi = hexValue(s[i + 1]);
            int lo = hexValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
               out += static_cast<char>((hi << 4) | lo);
               i += 2;
               continue;
            }
         }
         out += (plusAsSpace && c == '+') ? ' ' : c;
      }
      return out;
   }

   std::unordered_map<std::string, std::string> parseUrlEncoded(std::string_view s)
   {
      std::unordered_map<std::string, std::string> params;
      while (!s.empty()) {
         size_t amp = s.find('&');
         std::string_view pair = s.substr(0, amp);
         s = amp == std::string_view::npos ? std::string_view() : s.substr(amp + 1);
         if (pair.empty())
            continue;
         size_t eq = pair.find('=');
         std::string key = percentDecode(pair.substr(0, eq), true);
         std::string value = eq == std::string_view::npos ? std::string() : percentDecode(pair.substr(eq + 1), true);
         params[std::move(key)] = std::move(value);
      }
      return params;
   }

   PreferenceList<MimeType> parseAccept(std::string_view header)
   {
      PreferenceList<MimeType> list;
      forEachPreference(header, [&](const std::string& v, float q) {
         list.push_back(Preference<MimeType>(MimeType(v), q));
      });
      return list;
   }

   PreferenceList<Locale> parseAcceptLanguage(std::string_view header)
   {
      PreferenceList<Locale> list;
      forEachPreference(header, [&](const std::string& v, float q) {
         list.push_back(Preference<Locale>(Locale(v), q));
      });
      return list;
   }

   PreferenceList<TextCodec*> parseAcceptCharset(std::string_view header)
   {
      PreferenceList<TextCodec*> list;
      forEachPreference(header, [&](const std::string& v, float q) {
         list.push_back(Preference<TextCodec*>(TextCodec::codecForName(v), q));
      });
      return list;
   }

   HttpResponse dispatchToResource(const HttpRequest& httpRequest, Resource& root)
   {
      // --- HttpRequest -> Request ---
      const std::string& contentType = httpRequest.header("Content-Type");
      const std::byte* p = reinterpret_cast<const std::byte*>(httpRequest.body.data());
      Representation entity(ByteArray(p, p + httpRequest.body.size()),
                            MimeType(contentType.empty() ? std::string("application/octet-stream") : contentType));

      ClientInfo clientInfo(parseAccept(httpRequest.header("Accept")),
                            parseAcceptLanguage(httpRequest.header("Accept-Language")),
                            parseAcceptCharset(httpRequest.header("Accept-Charset")),
                            httpRequest.header("User-Agent"));

      Request request(Method::valueOf(httpRequest.method), clientInfo, &entity);
      request.setResourceRef(percentDecode(httpRequest.path, false));

      std::unordered_map<std::string, std::string> parameters = parseUrlEncoded(httpRequest.query);
      std::string_view mediaType = std::string_view(contentType).substr(0, contentType.find(';'));
      if (equalsIgnoreCase(trim(mediaType), "application/x-www-form-urlencoded")) {
         for (auto& kv : parseUrlEncoded(httpRequest.body))
            parameters[kv.first] = kv.second; // form fields override query string
      }
      request.setParameters(parameters);

      // --- dispatch ---
      Response response;
      response.setStatus(Status::SUCCESS_OK); // Status() leaves the code uninitialised
      root.handleRequest(request, response);

      // --- Response -> HttpResponse ---
      HttpResponse out;
      out.status = response.status().code();
      out.reason = response.status().name();
      out.setHeader("Server", "Nanogear");

      if (out.status >= 300 && out.status < 400 && !response.location().empty())
         out.setHeader("Location", response.location());

      if (response.expirationDate().isValid())
         out.setHeader("Expires", DateTimeFormatter::format(response.expirationDate(), DateTimeFormat::HTTP_FORMAT));

      if (const Representation* representation = response.representation()) {
         std::vector<MimeType> formats = representation->formats();
         if (!formats.empty()) {
            MimeType chosen = formats.front();
            if (formats.size() > 1) {
               MimeType negotiated = representation->format(clientInfo.acceptedMimeTypes());
               if (representation->hasFormat(negotiated))
                  chosen = negotiated;
            }
            out.setHeader("Content-Type", chosen.toString());
            out.body = toString(representation->data(chosen));
         }
      }
      return out;
   }

   HttpResponse dispatchToApplication(const HttpRequest& request)
   {
      Application* app = Application::instance();
      std::unique_ptr<Resource> root(app ? app->createRoot() : nullptr);
      if (!root)
         return HttpResponse(500, "No root resource: Application::createRoot() returned null\n", "text/plain");
      return dispatchToResource(request, *root);
   }
}
