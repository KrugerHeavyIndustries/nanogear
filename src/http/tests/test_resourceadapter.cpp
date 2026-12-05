#include "testclient.h"

#include <nanogear/http/resourceadapter.h>

#include <nanogear/application.h>
#include <nanogear/representation.h>
#include <nanogear/request.h>
#include <nanogear/response.h>
#include <nanogear/router.h>
#include <nanogear/status.h>

using namespace testing;

namespace
{
   class TextResource : public Resource
   {
   public:
      explicit TextResource(const std::string& text) : m_rep(text, "text/plain") {}
      void handleGet(const Request&, Response& response) override
      {
         response.setStatus(Status::SUCCESS_OK);
         response.setRepresentation(&m_rep);
      }
   private:
      Representation m_rep;
   };

   // Echoes the decoded resourceRef and sorted parameters.
   class ParamsResource : public Resource
   {
   public:
      void handleGet(const Request& request, Response& response) override { reply(request, response); }
      void handlePost(const Request& request, Response& response) override { reply(request, response); }
   private:
      void reply(const Request& request, Response& response)
      {
         std::map<std::string, std::string> sorted(request.parameters().begin(), request.parameters().end());
         std::string out = request.method().name() + " " + request.resourceRef();
         for (auto& kv : sorted)
            out += " " + kv.first + "=" + kv.second;
         m_rep = Representation(out, "text/plain");
         response.setStatus(Status::SUCCESS_OK);
         response.setRepresentation(&m_rep);
      }
      Representation m_rep;
   };

   class RedirectResource : public Resource
   {
   public:
      void handleGet(const Request&, Response& response) override
      {
         response.setStatus(Status::REDIRECTION_SEE_OTHER);
         response.setLocationRef("/target");
      }
   };

   class NegotiatingResource : public Resource
   {
   public:
      NegotiatingResource()
      {
         m_rep.setData("text/html", toBytes("<p>html</p>"));
         m_rep.setData("application/json", toBytes("{\"json\":true}"));
      }
      void handleGet(const Request&, Response& response) override
      {
         response.setStatus(Status::SUCCESS_OK);
         response.setRepresentation(&m_rep);
      }
   private:
      static ByteArray toBytes(const std::string& s)
      {
         auto p = reinterpret_cast<const std::byte*>(s.data());
         return ByteArray(p, p + s.size());
      }
      Representation m_rep;
   };

   class TestApplication : public Application
   {
   public:
      TestApplication() : Application(0, nullptr) {}
      Resource* createRoot() override
      {
         Router* router = new Router();
         router->attach("/", new TextResource("root"));
         router->attach("/hello world", new TextResource("decoded"));
         router->attach("/params", new ParamsResource());
         router->attach("/redirect", new RedirectResource());
         router->attach("/negotiate", new NegotiatingResource());
         return router;
      }
   };

   HttpRequest makeRequest(const std::string& method, const std::string& path, const std::string& query = "")
   {
      HttpRequest r;
      r.method = method;
      r.path = path;
      r.query = query;
      r.headers.emplace("Host", "test");
      return r;
   }
}

TEST_CASE("adapter: percent decoding and url-encoded parsing")
{
   CHECK(percentDecode("/a%20b%2Fc", false) == "/a b/c");
   CHECK(percentDecode("a+b", false) == "a+b");
   CHECK(percentDecode("a+b", true) == "a b");
   CHECK(percentDecode("bad%zzescape%", false) == "bad%zzescape%");
   CHECK(percentDecode("%4", false) == "%4");

   auto p = parseUrlEncoded("a=1&b=hello+world&c=%26&flag&&a=2");
   CHECK(p.at("a") == "2");
   CHECK(p.at("b") == "hello world");
   CHECK(p.at("c") == "&");
   CHECK(p.at("flag").empty());
   CHECK(p.size() == 4);
}

TEST_CASE("adapter: Accept header parsing")
{
   auto list = parseAccept("text/html, application/json;q=0.5 , */*;q=0.1,,");
   REQUIRE(list.size() == 3);
   CHECK(list[0].data().toString() == "text/html");
   CHECK(list[0].quality() == doctest::Approx(1.0f));
   CHECK(list[1].data().toString() == "application/json");
   CHECK(list[1].quality() == doctest::Approx(0.5f));
   CHECK(list[2].quality() == doctest::Approx(0.1f));
   CHECK(parseAccept("").empty());
   CHECK(parseAcceptLanguage("en-US,fr;q=0.8").size() == 2);
   CHECK(parseAcceptCharset("utf-8").size() == 1);
}

TEST_CASE("adapter: dispatch through a Router")
{
   TestApplication app;
   std::unique_ptr<Resource> root(app.createRoot());

   HttpResponse ok = dispatchToResource(makeRequest("GET", "/"), *root);
   CHECK(ok.status == 200);
   CHECK(ok.reason == "OK");
   CHECK(ok.body == "root");
   CHECK(ok.header("Content-Type") == "text/plain");
   CHECK(ok.header("Server") == "Nanogear");

   HttpResponse missing = dispatchToResource(makeRequest("GET", "/nope"), *root);
   CHECK(missing.status == 404);

   HttpResponse decoded = dispatchToResource(makeRequest("GET", "/hello%20world"), *root);
   CHECK(decoded.body == "decoded");

   HttpResponse notAllowed = dispatchToResource(makeRequest("DELETE", "/"), *root);
   CHECK(notAllowed.status == 405);

   HttpResponse redirect = dispatchToResource(makeRequest("GET", "/redirect"), *root);
   CHECK(redirect.status == 303);
   CHECK(redirect.header("Location") == "/target");
}

TEST_CASE("adapter: query and form parameters reach the resource")
{
   TestApplication app;
   std::unique_ptr<Resource> root(app.createRoot());

   HttpResponse q = dispatchToResource(makeRequest("GET", "/params", "x=1&y=two%20words"), *root);
   CHECK(q.body == "GET /params x=1 y=two words");

   HttpRequest post = makeRequest("POST", "/params", "x=query&keep=1");
   post.headers.emplace("Content-Type", "application/x-www-form-urlencoded; charset=utf-8");
   post.body = "x=form&z=3";
   HttpResponse f = dispatchToResource(post, *root);
   CHECK(f.body == "POST /params keep=1 x=form z=3");
}

TEST_CASE("adapter: content negotiation picks the client's preferred format")
{
   TestApplication app;
   std::unique_ptr<Resource> root(app.createRoot());

   HttpRequest json = makeRequest("GET", "/negotiate");
   json.headers.emplace("Accept", "text/html;q=0.4, application/json");
   HttpResponse r = dispatchToResource(json, *root);
   CHECK(r.header("Content-Type") == "application/json");
   CHECK(r.body == "{\"json\":true}");

   HttpRequest html = makeRequest("GET", "/negotiate");
   html.headers.emplace("Accept", "text/html");
   CHECK(dispatchToResource(html, *root).header("Content-Type") == "text/html");

   // Nothing acceptable: fall back to some available format rather than failing.
   HttpRequest none = makeRequest("GET", "/negotiate");
   none.headers.emplace("Accept", "image/png");
   HttpResponse fallback = dispatchToResource(none, *root);
   CHECK(fallback.status == 200);
   CHECK_FALSE(fallback.body.empty());
}

TEST_CASE("end to end: Application served by the native HttpServer")
{
   TestApplication app; // becomes Application::instance()
   RunningServer srv(nullptr); // default handler: dispatchToApplication
   Client c(srv.port());

   c.send(get("/"));
   auto r = c.read();
   CHECK(r.status == 200);
   CHECK(r.body == "root");
   CHECK(r.header("Server") == "Nanogear");

   c.send("POST /params HTTP/1.1\r\nHost: t\r\nContent-Type: application/x-www-form-urlencoded\r\n"
          "Content-Length: 11\r\n\r\nname=a+b&n=");
   CHECK(c.read().body == "POST /params n= name=a b");

   c.send(get("/missing"));
   auto nf = c.read();
   CHECK(nf.status == 404);
   CHECK(nf.body.find("404") != std::string::npos);
}
