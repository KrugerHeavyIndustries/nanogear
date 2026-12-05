/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_RESOURCEADAPTER_H
#define NANOGEAR_HTTP_RESOURCEADAPTER_H

#include <string>
#include <string_view>
#include <unordered_map>

#include <nanogear/locale.h>
#include <nanogear/mimetype.h>
#include <nanogear/preferencelist.h>
#include <nanogear/textcodec.h>

#include <nanogear/http/httpmessage.h>

class Resource;

namespace nanogear::http
{
   /*!
    * Translate an HttpRequest into a nanogear Request, let root handle it and
    * translate the nanogear Response back into an HttpResponse.
    */
   HttpResponse dispatchToResource(const HttpRequest& request, Resource& root);

   /*!
    * Default RequestHandler: dispatch to Application::instance()->createRoot(),
    * deleting the root resource afterwards.
    */
   HttpResponse dispatchToApplication(const HttpRequest& request);

   /*! Decode %XX escapes (and '+' as space when plusAsSpace). Invalid escapes are kept verbatim. */
   std::string percentDecode(std::string_view s, bool plusAsSpace);

   /*! Parse an application/x-www-form-urlencoded string. Later keys overwrite earlier ones. */
   std::unordered_map<std::string, std::string> parseUrlEncoded(std::string_view s);

   PreferenceList<MimeType> parseAccept(std::string_view header);
   PreferenceList<Locale> parseAcceptLanguage(std::string_view header);
   PreferenceList<TextCodec*> parseAcceptCharset(std::string_view header);
}

#endif
