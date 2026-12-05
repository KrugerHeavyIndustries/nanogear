/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_HTTP_HTTPPARSER_H
#define NANOGEAR_HTTP_HTTPPARSER_H

#include <cstddef>
#include <string>
#include <string_view>

#include <nanogear/http/httpmessage.h>

namespace nanogear::http
{
   struct ParserLimits
   {
      std::size_t maxRequestLine = 8 * 1024;
      std::size_t maxHeaderBytes = 16 * 1024; //!< request line + all header lines
      std::size_t maxHeaderCount = 100;
      std::size_t maxBodyBytes = 8 * 1024 * 1024;
   };

   /*!
    * \class HttpRequestParser
    * \brief Incremental (push) parser for HTTP/1.0 and HTTP/1.1 requests.
    *
    * Feed it bytes as they arrive; it consumes only what it can fully process,
    * so the caller keeps the unconsumed tail and appends to it. Supports
    * Content-Length and chunked bodies. Framing is validated strictly to avoid
    * request smuggling: conflicting lengths, obsolete line folding and
    * whitespace before the colon are rejected.
    */
   class HttpRequestParser
   {
   public:
      using Limits = ParserLimits;

      enum class Result
      {
         NeedMore,  //!< all input consumed, request incomplete
         Complete,  //!< a full request is available via takeRequest()
         Error      //!< malformed input; see errorStatus()
      };

      explicit HttpRequestParser(Limits limits = Limits()) : m_limits(limits) {}

      /*!
       * Parse as much of data as possible.
       * \param consumed set to the number of bytes consumed from data
       */
      Result parse(std::string_view data, std::size_t& consumed);

      /*! Move the completed request out and reset for the next one. */
      HttpRequest takeRequest();

      /*! Reset to the initial state, discarding any partial request. */
      void reset();

      /*! \return the HTTP status to answer with after Result::Error */
      int errorStatus() const { return m_errorStatus; }

      /*! \return a short description of the last error */
      const std::string& errorMessage() const { return m_errorMessage; }

      /*! \return true once the header section has been parsed */
      bool headersComplete() const;

      /*! \return true if headers are complete, "Expect: 100-continue" was sent and body bytes are pending */
      bool expectsContinue() const;

      /*! \return the request parsed so far (headers valid once headersComplete()) */
      const HttpRequest& request() const { return m_request; }

   private:
      enum class State
      {
         RequestLine,
         Headers,
         Body,
         ChunkSize,
         ChunkData,
         ChunkDataEnd,
         Trailers,
         Complete,
         Error
      };

      Result fail(int status, const char* message);
      bool parseRequestLine(std::string_view line);
      bool parseHeaderLine(std::string_view line, bool trailer);
      bool finishHeaders();
      bool parseChunkSize(std::string_view line);

      Limits m_limits;
      State m_state = State::RequestLine;
      HttpRequest m_request;
      std::size_t m_headerBytes = 0;
      std::size_t m_headerCount = 0;
      std::size_t m_remaining = 0; //!< body / current chunk bytes still expected
      int m_errorStatus = 0;
      std::string m_errorMessage;
   };
}

#endif
