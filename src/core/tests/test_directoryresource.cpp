#include <doctest/doctest.h>

#include <nanogear/directoryresource.h>
#include <nanogear/request.h>
#include <nanogear/response.h>
#include <nanogear/status.h>

#include <cstdlib>
#include <fstream>
#include <string>

#include <unistd.h>

namespace
{
   /*!
    * A temporary tree:
    *   <base>/root/{hello.txt, page.HTML, data.bin, we<i>rd&.txt, sub/index.html, plain/a.txt}
    *   <base>/outside/secret.txt
    *   <base>/root/escape   -> ../outside             (directory symlink out of the root)
    *   <base>/root/leak.txt -> ../outside/secret.txt  (file symlink out of the root)
    */
   struct Tree
   {
      std::string base, root;

      Tree()
      {
         const char* tmp = std::getenv("TMPDIR");
         std::string dirTemplate = std::string(tmp && *tmp ? tmp : "/tmp") + "/nanogear-dir-XXXXXX";
         REQUIRE(::mkdtemp(&dirTemplate[0]) != nullptr);
         base = dirTemplate;
         root = base + "/root";
         run("mkdir -p '" + root + "/sub' '" + root + "/plain' '" + base + "/outside'");
         write(root + "/hello.txt", "hello");
         write(root + "/page.HTML", "<p>page</p>");
         write(root + "/data.bin", std::string("\0\1\2", 3));
         write(root + "/we<i>rd&.txt", "weird");
         write(root + "/sub/index.html", "<h1>sub index</h1>");
         write(root + "/plain/a.txt", "a");
         write(base + "/outside/secret.txt", "secret");
         REQUIRE(::symlink("../outside", (root + "/escape").c_str()) == 0);
         REQUIRE(::symlink("../outside/secret.txt", (root + "/leak.txt").c_str()) == 0);
      }

      ~Tree() { run("rm -rf '" + base + "'"); }

      static void write(const std::string& path, const std::string& content)
      {
         std::ofstream(path, std::ios::binary) << content;
      }

      static void run(const std::string& command) { REQUIRE(std::system(command.c_str()) == 0); }
   };

   struct Result
   {
      int status = 0;
      std::string contentType;
      std::string body;
   };

   Result get(DirectoryResource& resource, const std::string& path)
   {
      ClientInfo info{PreferenceList<MimeType>(), PreferenceList<Locale>(), PreferenceList<TextCodec*>()};
      Request request(Method::GET, info, nullptr);
      request.setResourceRef(path);
      Response response;
      response.setStatus(Status::SUCCESS_OK);
      resource.handleRequest(request, response);

      Result result;
      result.status = response.status().code();
      if (const Representation* r = response.representation()) {
         std::vector<MimeType> formats = r->formats();
         if (!formats.empty()) {
            result.contentType = formats.front().toString();
            ByteArray data = r->data(formats.front());
            result.body.assign(reinterpret_cast<const char*>(data.data()), data.size());
         }
      }
      return result;
   }
}

TEST_CASE("DirectoryResource: MIME types come from the extension")
{
   DirectoryResource resource(".");
   CHECK(resource.mimeTypeFor("a/style.css") == "text/css");
   CHECK(resource.mimeTypeFor("app.js") == "text/javascript");
   CHECK(resource.mimeTypeFor("PAGE.HTML") == "text/html");
   CHECK(resource.mimeTypeFor("logo.svg") == "image/svg+xml");
   CHECK(resource.mimeTypeFor("archive.unknown") == "application/octet-stream");
   CHECK(resource.mimeTypeFor("Makefile") == "application/octet-stream");

   resource.mimeMappings()["css"] = "text/x-custom";
   resource.mimeMappings()["foo"] = "application/x-foo";
   CHECK(resource.mimeTypeFor("style.css") == "text/x-custom"); // overrides win
   CHECK(resource.mimeTypeFor("thing.foo") == "application/x-foo");
}

TEST_CASE("DirectoryResource: serves file contents with their type")
{
   Tree tree;
   DirectoryResource resource(tree.root);

   Result r = get(resource, "/hello.txt");
   CHECK(r.status == 200);
   CHECK(r.contentType == "text/plain");
   CHECK(r.body == "hello");

   r = get(resource, "/page.HTML");
   CHECK(r.contentType == "text/html");
   CHECK(r.body == "<p>page</p>");

   r = get(resource, "/data.bin");
   CHECK(r.contentType == "application/octet-stream");
   CHECK(r.body == std::string("\0\1\2", 3));

   CHECK(get(resource, "/missing.txt").status == 404);
}

TEST_CASE("DirectoryResource: index files and listings")
{
   Tree tree;
   DirectoryResource resource(tree.root);
   resource.setIndexName("index.html");

   Result r = get(resource, "/sub/");
   CHECK(r.status == 200);
   CHECK(r.body == "<h1>sub index</h1>");

   r = get(resource, "/plain");
   CHECK(r.status == 200);
   CHECK((r.contentType == "text/html" || r.contentType == "application/xhtml+xml")); // negotiated
   CHECK(r.body.find("href=\"/plain/a.txt\"") != std::string::npos);
   CHECK(r.body.find(tree.base) == std::string::npos); // no filesystem paths leak

   resource.setIndexAllowed(false);
   CHECK(get(resource, "/plain").status == 403);
   CHECK(get(resource, "/sub").status == 200); // an index file is still served
}

TEST_CASE("DirectoryResource: listings escape file names")
{
   Tree tree;
   DirectoryResource resource(tree.root);

   Result r = get(resource, "/");
   REQUIRE(r.status == 200);
   CHECK(r.body.find("<i>") == std::string::npos);
   CHECK(r.body.find(">we&lt;i&gt;rd&amp;.txt</a>") != std::string::npos);
   CHECK(r.body.find("href=\"/we%3Ci%3Erd%26.txt\"") != std::string::npos);
}

TEST_CASE("DirectoryResource: nothing outside the root is reachable")
{
   Tree tree;
   DirectoryResource resource(tree.root);

   for (const char* path : {"/../outside/secret.txt", "/sub/../../outside/secret.txt", "/..", "/sub/..",
                            "/escape/secret.txt", "/escape", "/escape/", "/leak.txt"}) {
      CAPTURE(path);
      Result r = get(resource, path);
      CHECK(r.status == 404);
      CHECK(r.body.find("secret") == std::string::npos);
   }

   // A NUL can't smuggle in a different extension or path.
   CHECK(get(resource, std::string("/hello.txt\0.png", 15)).status == 404);

   // The listing doesn't follow the escaping symlink either.
   Result listing = get(resource, "/");
   CHECK(listing.body.find("secret") == std::string::npos);
}
