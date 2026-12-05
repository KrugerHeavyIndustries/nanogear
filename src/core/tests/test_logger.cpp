#include <doctest/doctest.h>

#include <nanogear/logger.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <stdexcept>
#include <thread>

#include <unistd.h>

using namespace nanogear;

namespace
{
   /*! Fresh default configuration with output captured in memory. */
   struct Capture
   {
      std::shared_ptr<MemorySink> sink = std::make_shared<MemorySink>();
      Capture()
      {
         Log::reset();
         Log::setSink(sink);
      }
      ~Capture()
      {
         Log::reset();
         Log::clearSinks(); // keep test output quiet
      }
   };

   std::string readFile(const std::string& path)
   {
      std::ifstream in(path);
      return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
   }
}

TEST_CASE("logger: level names")
{
   LogLevel l;
   CHECK(parseLogLevel("TRACE", l));
   CHECK(l == LogLevel::Trace);
   CHECK(parseLogLevel("Warning", l));
   CHECK(l == LogLevel::Warn);
   CHECK(parseLogLevel("off", l));
   CHECK(l == LogLevel::Off);
   CHECK_FALSE(parseLogLevel("loud", l));
   CHECK(std::string(logLevelName(LogLevel::Error)) == "ERROR");
}

TEST_CASE("logger: Log::get returns one logger per name")
{
   CHECK(&Log::get("test.same") == &Log::get("test.same"));
   CHECK(&Log::get("test.same") != &Log::get("test.other"));
   CHECK(Log::get("test.same").name() == "test.same");
}

TEST_CASE("logger: default root level is Info")
{
   Capture c;
   Logger& log = Log::get("test.defaults");
   CHECK(Log::level() == LogLevel::Info);
   CHECK_FALSE(log.enabled(LogLevel::Debug));
   CHECK(log.enabled(LogLevel::Info));
   CHECK(log.enabled(LogLevel::Error));
   CHECK_FALSE(log.enabled(LogLevel::Off)); // Off is never a loggable level

   log.debug("hidden");
   log.info("shown");
   log.error("also shown");
   CHECK(c.sink->size() == 2);
}

TEST_CASE("logger: levels follow the dotted hierarchy")
{
   Capture c;
   Logger& a = Log::get("h");
   Logger& ab = Log::get("h.b");
   Logger& abc = Log::get("h.b.c");
   Logger& abx = Log::get("h.bx"); // shares a prefix but is not a child

   Log::setLevel("h.b", LogLevel::Debug);
   CHECK(a.level() == LogLevel::Info);
   CHECK(ab.level() == LogLevel::Debug);
   CHECK(abc.level() == LogLevel::Debug);
   CHECK(abx.level() == LogLevel::Info);

   // More specific wins, regardless of order.
   Log::setLevel("h.b.c", LogLevel::Error);
   Log::setLevel("h", LogLevel::Trace);
   CHECK(a.level() == LogLevel::Trace);
   CHECK(abx.level() == LogLevel::Trace);
   CHECK(ab.level() == LogLevel::Debug);
   CHECK(abc.level() == LogLevel::Error);

   // Loggers created after configuration pick it up too.
   CHECK(Log::get("h.b.new").level() == LogLevel::Debug);

   Log::clearLevel("h.b");
   CHECK(ab.level() == LogLevel::Trace);

   Log::setLevel(LogLevel::Warn); // root does not override explicit levels
   CHECK(Log::get("unrelated.logger").level() == LogLevel::Warn);
   CHECK(a.level() == LogLevel::Trace);
}

TEST_CASE("logger: configure() spec strings")
{
   Capture c;
   Log::configure(" warn , cfg.a=trace,cfg.b.c = OFF ,, ");
   CHECK(Log::level() == LogLevel::Warn);
   CHECK(Log::get("cfg.a.x").level() == LogLevel::Trace);
   CHECK(Log::get("cfg.b.c").level() == LogLevel::Off);
   CHECK(Log::get("cfg.b").level() == LogLevel::Warn);

   // Invalid specs are rejected atomically: nothing changes.
   CHECK_THROWS_AS(Log::configure("debug,cfg.a=loud"), std::invalid_argument);
   CHECK_THROWS_AS(Log::configure("=info"), std::invalid_argument);
   CHECK_THROWS_AS(Log::configure("verbose"), std::invalid_argument);
   CHECK(Log::level() == LogLevel::Warn);
   CHECK(Log::get("cfg.a").level() == LogLevel::Trace);
}

TEST_CASE("logger: arguments are not evaluated when disabled")
{
   Capture c;
   Logger& log = Log::get("test.lazy");
   int evaluated = 0;
   auto expensive = [&] { ++evaluated; return "value"; };

   NG_LOG_DEBUG(log, "computed {}", expensive());
   CHECK(evaluated == 0);
   CHECK(c.sink->size() == 0);

   NG_LOG_INFO(log, "computed {}", expensive());
   CHECK(evaluated == 1);
   CHECK(c.sink->contains("computed value"));

   // The macro is a single statement and safe in an unbraced if/else.
   bool flag = false;
   if (flag)
      NG_LOG_INFO(log, "not taken");
   else
      NG_LOG_INFO(log, "else branch");
   CHECK(c.sink->contains("else branch"));
   CHECK_FALSE(c.sink->contains("not taken"));
}

TEST_CASE("logger: positional formatting")
{
   Capture c;
   Logger& log = Log::get("test.format");

   NG_LOG_INFO(log, "{} + {} = {}", 1, 2, 3);
   NG_LOG_INFO(log, "{1} before {0}", "second", "first");
   NG_LOG_INFO(log, "{:>5}|{:.2f}|{:#x}|{}", "ab", 3.14159, 255, LogLevel::Warn);
   log.warn("{} {}", "via", std::string("method"));
   log.info("no arguments, {{braces}} escaped");

   auto entries = c.sink->entries();
   REQUIRE(entries.size() == 5);
   CHECK(entries[0].message == "1 + 2 = 3");
   CHECK(entries[1].message == "first before second");
   CHECK(entries[2].message == "   ab|3.14|0xff|WARN");
   CHECK(entries[3].message == "via method");
   CHECK(entries[3].level == LogLevel::Warn);
   CHECK(entries[4].message == "no arguments, {braces} escaped");
}

TEST_CASE("logger: a bad runtime format string is logged, not thrown")
{
   Capture c;
   Logger& log = Log::get("test.format");
   CHECK_NOTHROW(NG_LOG_INFO(log, fmt::runtime("missing {} {}"), 1));
   REQUIRE(c.sink->size() == 1);
   CHECK(c.sink->contains("log format error"));
   CHECK(c.sink->contains("missing {} {}"));
}

TEST_CASE("logger: records carry level, name, location and thread")
{
   Capture c;
   std::vector<LogRecord> seen;
   std::vector<std::string> files;
   std::vector<unsigned> threads;
   Log::addSink(std::make_shared<CallbackSink>([&](const LogRecord& r, const std::string&) {
      files.push_back(r.file ? r.file : "");
      threads.push_back(r.thread);
      seen.push_back(r);
   }));

   Logger& log = Log::get("test.record");
   int line = __LINE__ + 1;
   NG_LOG_WARN(log, "here");
   std::thread([&] { NG_LOG_WARN(log, "there"); }).join();

   REQUIRE(seen.size() == 2);
   CHECK(seen[0].level == LogLevel::Warn);
   CHECK(seen[0].line == line);
   CHECK(files[0].find("test_logger.cpp") != std::string::npos);
   CHECK(threads[0] != threads[1]);

   auto entries = c.sink->entries();
   REQUIRE(entries.size() == 2);
   CHECK(entries[0].logger == "test.record");
   CHECK(entries[0].message == "here");
}

TEST_CASE("logger: default format")
{
   Capture c;
   Log::get("fmt.test").info("hello world");
   auto entries = c.sink->entries();
   REQUIRE(entries.size() == 1);
   std::regex pattern(R"(^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z INFO  \[fmt\.test\] \(T\d+\) hello world$)");
   CHECK_MESSAGE(std::regex_match(entries[0].formatted, pattern), entries[0].formatted);
}

TEST_CASE("logger: custom formatter, several sinks, and a failing sink")
{
   Capture c;
   auto custom = std::make_shared<MemorySink>([](const LogRecord& r) {
      return std::string(logLevelName(r.level)) + "|" + std::string(r.logger) + "|" + std::string(r.message);
   });
   Log::addSink(std::make_shared<CallbackSink>([](const LogRecord&, const std::string&) {
      throw std::runtime_error("broken sink");
   }));
   Log::addSink(custom);

   Log::get("multi").error("boom");
   CHECK(c.sink->size() == 1); // sink before the broken one
   REQUIRE(custom->size() == 1); // sink after it still receives the record
   CHECK(custom->entries()[0].formatted == "ERROR|multi|boom");

   Log::clearSinks();
   Log::get("multi").error("dropped");
   CHECK(custom->size() == 1);
}

TEST_CASE("logger: StreamSink")
{
   Capture c;
   std::ostringstream out;
   Log::setSink(std::make_shared<StreamSink>(out, [](const LogRecord& r) { return std::string(r.message); }));
   Log::get("stream").info("one");
   Log::get("stream").info("two");
   CHECK(out.str() == "one\ntwo\n");
}

TEST_CASE("logger: FileSink appends and survives rotation via reopen()")
{
   Capture c;
   char dirTemplate[] = "/tmp/nanogear-log-XXXXXX";
   REQUIRE(::mkdtemp(dirTemplate) != nullptr);
   std::string dir = dirTemplate;
   std::string path = dir + "/app.log";
   std::string rotated = dir + "/app.log.1";

   auto file = std::make_shared<FileSink>(path, [](const LogRecord& r) { return std::string(r.message); });
   Log::setSink(file);
   Log::get("file").info("before rotation");
   CHECK(readFile(path) == "before rotation\n");

   REQUIRE(std::rename(path.c_str(), rotated.c_str()) == 0);
   Log::get("file").info("still old file");
   file->reopen();
   Log::get("file").info("after rotation");

   CHECK(readFile(rotated) == "before rotation\nstill old file\n");
   CHECK(readFile(path) == "after rotation\n");

   CHECK_THROWS_AS(FileSink(dir + "/missing-dir/x.log"), std::system_error);

   Log::clearSinks();
   file.reset();
   std::remove(path.c_str());
   std::remove(rotated.c_str());
   ::rmdir(dir.c_str());
}

TEST_CASE("logger: concurrent logging delivers every record intact")
{
   Capture c;
   constexpr int kThreads = 8, kMessages = 2000;
   Logger& log = Log::get("concurrent");
   std::vector<std::thread> threads;
   for (int t = 0; t < kThreads; ++t)
      threads.emplace_back([&, t] {
         for (int i = 0; i < kMessages; ++i)
            NG_LOG_INFO(log, "thread {} message {}", t, i);
      });
   for (auto& th : threads)
      th.join();

   auto entries = c.sink->entries();
   REQUIRE(entries.size() == kThreads * kMessages);
   std::set<std::string> unique;
   for (const auto& e : entries)
      unique.insert(e.message);
   CHECK(unique.size() == entries.size()); // nothing lost or merged
}

TEST_CASE("logger: reconfiguring while other threads log")
{
   Capture c;
   std::atomic<bool> stop{false};
   std::vector<std::thread> loggers;
   for (int t = 0; t < 4; ++t)
      loggers.emplace_back([&, t] {
         Logger& log = Log::get("race." + std::to_string(t));
         while (!stop)
            NG_LOG_DEBUG(log, "tick");
      });
   for (int i = 0; i < 200; ++i) {
      Log::configure(i % 2 ? "race=debug" : "race=info");
      if (i % 50 == 0)
         Log::addSink(std::make_shared<MemorySink>());
   }
   stop = true;
   for (auto& th : loggers)
      th.join();
   CHECK(true); // success means no crash, and no data race under TSan
}
