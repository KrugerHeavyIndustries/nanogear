#include <doctest/doctest.h>

#include <nanogear/http/httpparser.h>

using namespace nanogear::http;
using Result = HttpRequestParser::Result;

namespace
{
   // Feed everything at once; expect exactly one complete request consuming all input.
   HttpRequest parseOne(const std::string& raw, HttpRequestParser::Limits limits = {})
   {
      HttpRequestParser parser(limits);
      size_t consumed = 0;
      Result r = parser.parse(raw, consumed);
      REQUIRE(r == Result::Complete);
      CHECK(consumed == raw.size());
      return parser.takeRequest();
   }

   int parseError(const std::string& raw, HttpRequestParser::Limits limits = {})
   {
      HttpRequestParser parser(limits);
      size_t consumed = 0;
      Result r = parser.parse(raw, consumed);
      REQUIRE(r == Result::Error);
      return parser.errorStatus();
   }
}

TEST_CASE("parser: simple GET")
{
   HttpRequest r = parseOne("GET /hello/world?a=1&b=2 HTTP/1.1\r\nHost: example\r\nUser-Agent: test\r\n\r\n");
   CHECK(r.method == "GET");
   CHECK(r.target == "/hello/world?a=1&b=2");
   CHECK(r.path == "/hello/world");
   CHECK(r.query == "a=1&b=2");
   CHECK(r.versionMajor == 1);
   CHECK(r.versionMinor == 1);
   CHECK(r.header("host") == "example");
   CHECK(r.header("USER-AGENT") == "test");
   CHECK(r.body.empty());
   CHECK(r.keepAlive());
}

TEST_CASE("parser: header values are trimmed and bare LF is accepted")
{
   HttpRequest r = parseOne("GET / HTTP/1.1\nHost:   spaced  \t\n\n");
   CHECK(r.header("Host") == "spaced");
}

TEST_CASE("parser: leading empty lines are ignored")
{
   HttpRequest r = parseOne("\r\n\r\nGET / HTTP/1.1\r\nHost: x\r\n\r\n");
   CHECK(r.method == "GET");
}

TEST_CASE("parser: absolute-form target is reduced to path and query")
{
   HttpRequest r = parseOne("GET http://example.com:8080/a/b?x=y HTTP/1.1\r\nHost: example.com\r\n\r\n");
   CHECK(r.path == "/a/b");
   CHECK(r.query == "x=y");
   HttpRequest r2 = parseOne("GET http://example.com HTTP/1.1\r\nHost: example.com\r\n\r\n");
   CHECK(r2.path == "/");
}

TEST_CASE("parser: byte-at-a-time feeding produces the same request")
{
   std::string raw = "POST /submit HTTP/1.1\r\nHost: x\r\nContent-Length: 11\r\n\r\nhello world";
   HttpRequestParser parser;
   std::string buffer;
   Result r = Result::NeedMore;
   for (char c : raw) {
      buffer += c;
      size_t consumed = 0;
      r = parser.parse(buffer, consumed);
      buffer.erase(0, consumed);
      if (r != Result::NeedMore)
         break;
   }
   REQUIRE(r == Result::Complete);
   CHECK(buffer.empty());
   HttpRequest req = parser.takeRequest();
   CHECK(req.method == "POST");
   CHECK(req.body == "hello world");
}

TEST_CASE("parser: pipelined requests are consumed one at a time")
{
   std::string raw = "GET /1 HTTP/1.1\r\nHost: x\r\n\r\n"
                     "POST /2 HTTP/1.1\r\nHost: x\r\nContent-Length: 3\r\n\r\nabc"
                     "GET /3 HTTP/1.1\r\nHost: x\r\n\r\n";
   HttpRequestParser parser;
   std::string_view rest = raw;
   std::vector<std::string> paths;
   while (!rest.empty()) {
      size_t consumed = 0;
      REQUIRE(parser.parse(rest, consumed) == Result::Complete);
      rest.remove_prefix(consumed);
      paths.push_back(parser.takeRequest().path);
   }
   CHECK(paths == std::vector<std::string>{"/1", "/2", "/3"});
}

TEST_CASE("parser: chunked body with extensions and trailers")
{
   HttpRequest r = parseOne("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n"
                            "5;name=value\r\nhello\r\n"
                            "6\r\n world\r\n"
                            "0\r\nX-Trailer: ignored\r\n\r\n");
   CHECK(r.body == "hello world");
   CHECK(r.header("X-Trailer").empty());
}

TEST_CASE("parser: HTTP/1.0 connection semantics")
{
   CHECK_FALSE(parseOne("GET / HTTP/1.0\r\n\r\n").keepAlive());
   CHECK(parseOne("GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n").keepAlive());
   CHECK_FALSE(parseOne("GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n").keepAlive());
}

TEST_CASE("parser: identical repeated Content-Length is accepted")
{
   HttpRequest r = parseOne("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 2, 2\r\nContent-Length: 2\r\n\r\nok");
   CHECK(r.body == "ok");
}

TEST_CASE("parser: malformed requests are rejected with the right status")
{
   CHECK(parseError("GET /\r\n\r\n") == 400);                                 // missing version
   CHECK(parseError("GET  / HTTP/1.1\r\nHost: x\r\n\r\n") == 400);            // double space
   CHECK(parseError("G(T / HTTP/1.1\r\nHost: x\r\n\r\n") == 400);             // bad method token
   CHECK(parseError("GET / HTTP/2.0\r\nHost: x\r\n\r\n") == 505);
   CHECK(parseError("GET / HTTP/1.1\r\n\r\n") == 400);                        // no Host
   CHECK(parseError("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n") == 400);  // two Hosts
   CHECK(parseError("GET foo HTTP/1.1\r\nHost: x\r\n\r\n") == 400);           // not origin-form
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nBad Header: y\r\n\r\n") == 400);
   CHECK(parseError("GET / HTTP/1.1\r\nHost : x\r\n\r\n") == 400);            // space before colon
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nX: a\r\n  folded\r\n\r\n") == 400);
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nNoColon\r\n\r\n") == 400);
}

TEST_CASE("parser: request smuggling vectors are rejected")
{
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 3\r\nContent-Length: 4\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: -1\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1e3\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: identity\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: gzip, chunked\r\n\r\n") == 501);
   CHECK(parseError("POST / HTTP/1.0\r\nTransfer-Encoding: chunked\r\n\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n") == 400);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabcX\r\n") == 400);
}

TEST_CASE("parser: limits")
{
   HttpRequestParser::Limits limits;
   limits.maxBodyBytes = 10;
   limits.maxHeaderBytes = 200;
   limits.maxHeaderCount = 3;
   limits.maxRequestLine = 64;

   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 11\r\n\r\n", limits) == 413);
   CHECK(parseError("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n"
                    "6\r\nabcdef\r\n6\r\n", limits) == 413);
   CHECK(parseError("GET /" + std::string(100, 'a') + " HTTP/1.1\r\n", limits) == 414);
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nA: 1\r\nB: 2\r\nC: 3\r\n\r\n", limits) == 431);
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nBig: " + std::string(300, 'v') + "\r\n\r\n", limits) == 431);

   // An unterminated header line must not grow without bound.
   CHECK(parseError("GET / HTTP/1.1\r\nHost: x\r\nBig: " + std::string(300, 'v'), limits) == 431);
}

TEST_CASE("parser: 100-continue detection")
{
   HttpRequestParser parser;
   std::string head = "PUT / HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n";
   size_t consumed = 0;
   REQUIRE(parser.parse(head, consumed) == Result::NeedMore);
   CHECK(parser.headersComplete());
   CHECK(parser.expectsContinue());
   REQUIRE(parser.parse("data", consumed) == Result::Complete);
   CHECK(parser.takeRequest().body == "data");
   CHECK_FALSE(parser.expectsContinue());
}

TEST_CASE("response serialisation")
{
   HttpResponse r(200, "hi", "text/plain");
   r.setHeader("X-Test", "1");
   std::string s = r.serialize(1, 1);
   CHECK(s.rfind("HTTP/1.1 200 OK\r\n", 0) == 0);
   CHECK(s.find("Content-Length: 2\r\n") != std::string::npos);
   CHECK(s.find("Content-Type: text/plain\r\n") != std::string::npos);
   CHECK(s.substr(s.size() - 6) == "\r\n\r\nhi");

   // HEAD: headers describe the body but it is omitted
   std::string head = r.serialize(1, 1, false);
   CHECK(head.find("Content-Length: 2\r\n") != std::string::npos);
   CHECK(head.substr(head.size() - 4) == "\r\n\r\n");

   // 204 / 304 never carry a body or Content-Length
   HttpResponse empty(204, "ignored");
   std::string e = empty.serialize(1, 1);
   CHECK(e.find("Content-Length") == std::string::npos);
   CHECK(e.find("ignored") == std::string::npos);

   // Header injection is filtered
   HttpResponse evil(200);
   evil.setHeader("X-Evil", "a\r\nSet-Cookie: pwned=1");
   CHECK(evil.serialize(1, 1).find("pwned") == std::string::npos);

   // Custom reason phrase
   HttpResponse custom(299);
   custom.reason = "Custom";
   CHECK(custom.serialize(1, 1).rfind("HTTP/1.1 299 Custom\r\n", 0) == 0);
}
