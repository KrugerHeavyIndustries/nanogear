/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#include <nanogear/logger.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <map>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <unistd.h>

namespace nanogear
{
   namespace
   {
      std::string_view trim(std::string_view s)
      {
         while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
            s.remove_prefix(1);
         while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
            s.remove_suffix(1);
         return s;
      }

      bool equalsIgnoreCase(std::string_view a, std::string_view b)
      {
         return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                   return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
                });
      }

      unsigned currentThreadNumber()
      {
         static std::atomic<unsigned> next{1};
         thread_local unsigned number = next.fetch_add(1, std::memory_order_relaxed);
         return number;
      }

      /*! Parsed form of a Log::configure() spec. */
      struct Spec
      {
         bool hasRoot = false;
         LogLevel root = LogLevel::Info;
         std::vector<std::pair<std::string, LogLevel>> levels;
      };

      Spec parseSpec(std::string_view spec)
      {
         Spec out;
         while (!spec.empty()) {
            size_t comma = spec.find(',');
            std::string_view item = trim(spec.substr(0, comma));
            spec = comma == std::string_view::npos ? std::string_view() : spec.substr(comma + 1);
            if (item.empty())
               continue;

            size_t eq = item.find('=');
            LogLevel level;
            if (eq == std::string_view::npos) {
               if (!parseLogLevel(item, level))
                  throw std::invalid_argument("unknown log level '" + std::string(item) + "'");
               out.hasRoot = true;
               out.root = level;
               continue;
            }
            std::string_view name = trim(item.substr(0, eq));
            std::string_view value = trim(item.substr(eq + 1));
            if (name.empty())
               throw std::invalid_argument("missing logger name in '" + std::string(item) + "'");
            if (!parseLogLevel(value, level))
               throw std::invalid_argument("unknown log level '" + std::string(value) + "'");
            out.levels.emplace_back(std::string(name), level);
         }
         return out;
      }
   }

   // ------------------------------------------------------------------
   // Levels and formatting
   // ------------------------------------------------------------------

   const char* logLevelName(LogLevel level)
   {
      switch (level) {
      case LogLevel::Trace: return "TRACE";
      case LogLevel::Debug: return "DEBUG";
      case LogLevel::Info:  return "INFO";
      case LogLevel::Warn:  return "WARN";
      case LogLevel::Error: return "ERROR";
      case LogLevel::Off:   return "OFF";
      }
      return "?";
   }

   bool parseLogLevel(std::string_view name, LogLevel& level)
   {
      static const std::pair<const char*, LogLevel> names[] = {
         {"trace", LogLevel::Trace}, {"debug", LogLevel::Debug}, {"info", LogLevel::Info},
         {"warn", LogLevel::Warn},   {"warning", LogLevel::Warn}, {"error", LogLevel::Error},
         {"off", LogLevel::Off},     {"none", LogLevel::Off},
      };
      for (const auto& n : names)
         if (equalsIgnoreCase(name, n.first)) {
            level = n.second;
            return true;
         }
      return false;
   }

   std::string defaultLogFormat(const LogRecord& r)
   {
      using namespace std::chrono;
      auto sinceEpoch = r.time.time_since_epoch();
      std::time_t secs = static_cast<std::time_t>(duration_cast<seconds>(sinceEpoch).count());
      int millis = static_cast<int>(duration_cast<milliseconds>(sinceEpoch).count() % 1000);
      std::tm tm{};
      ::gmtime_r(&secs, &tm);

      char stamp[40];
      std::size_t n = std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &tm);
      std::snprintf(stamp + n, sizeof(stamp) - n, ".%03dZ", millis);

      char level[8];
      std::snprintf(level, sizeof(level), "%-5s", logLevelName(r.level));

      std::string out;
      out.reserve(64 + r.logger.size() + r.message.size());
      out += stamp;
      out += ' ';
      out += level;
      out += " [";
      out += r.logger;
      out += "] (T";
      out += std::to_string(r.thread);
      out += ") ";
      out += r.message;
      return out;
   }

   // ------------------------------------------------------------------
   // Sinks
   // ------------------------------------------------------------------

   LogSink::LogSink(LogFormatter formatter) :
      m_formatter(formatter ? std::move(formatter) : LogFormatter(defaultLogFormat))
   {
   }

   ConsoleSink::ConsoleSink(Colour colour, LogFormatter formatter) :
      LogSink(std::move(formatter)),
      m_colour(colour == Colour::Always || (colour == Colour::Auto && ::isatty(STDERR_FILENO)))
   {
   }

   void ConsoleSink::write(const LogRecord& record)
   {
      std::string line = format(record);
      if (m_colour) {
         const char* code = nullptr;
         switch (record.level) {
         case LogLevel::Trace:
         case LogLevel::Debug: code = "\033[2m"; break;   // dim
         case LogLevel::Warn:  code = "\033[33m"; break;  // yellow
         case LogLevel::Error: code = "\033[31m"; break;  // red
         default: break;
         }
         if (code)
            line = code + line + "\033[0m";
      }
      line += '\n';
      std::fwrite(line.data(), 1, line.size(), stderr);
   }

   void ConsoleSink::flush()
   {
      std::fflush(stderr);
   }

   StreamSink::StreamSink(std::ostream& stream, LogFormatter formatter) :
      LogSink(std::move(formatter)), m_stream(stream)
   {
   }

   void StreamSink::write(const LogRecord& record)
   {
      m_stream << format(record) << '\n';
   }

   void StreamSink::flush()
   {
      m_stream.flush();
   }

   FileSink::FileSink(std::string path, LogFormatter formatter) :
      LogSink(std::move(formatter)), m_path(std::move(path))
   {
      open();
   }

   void FileSink::open()
   {
      m_file.close();
      m_file.clear();
      m_file.open(m_path, std::ios::out | std::ios::app);
      if (!m_file)
         throw std::system_error(errno ? errno : EIO, std::generic_category(), "open log file " + m_path);
   }

   void FileSink::write(const LogRecord& record)
   {
      std::string line = format(record);
      std::lock_guard<std::mutex> lock(m_mutex);
      m_file << line << '\n';
      m_file.flush();
   }

   void FileSink::flush()
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      m_file.flush();
   }

   void FileSink::reopen()
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      open();
   }

   CallbackSink::CallbackSink(Callback callback, LogFormatter formatter) :
      LogSink(std::move(formatter)), m_callback(std::move(callback))
   {
   }

   void CallbackSink::write(const LogRecord& record)
   {
      if (m_callback)
         m_callback(record, format(record));
   }

   MemorySink::MemorySink(LogFormatter formatter) : LogSink(std::move(formatter))
   {
   }

   void MemorySink::write(const LogRecord& record)
   {
      Entry e{record.level, std::string(record.logger), std::string(record.message), format(record)};
      std::lock_guard<std::mutex> lock(m_mutex);
      m_entries.push_back(std::move(e));
   }

   std::vector<MemorySink::Entry> MemorySink::entries() const
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      return m_entries;
   }

   std::size_t MemorySink::size() const
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      return m_entries.size();
   }

   bool MemorySink::contains(std::string_view text, std::string_view logger) const
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      return std::any_of(m_entries.begin(), m_entries.end(), [&](const Entry& e) {
         return (logger.empty() || e.logger == logger) && e.message.find(text) != std::string::npos;
      });
   }

   void MemorySink::clear()
   {
      std::lock_guard<std::mutex> lock(m_mutex);
      m_entries.clear();
   }

   // ------------------------------------------------------------------
   // Registry
   // ------------------------------------------------------------------

   class LogRegistry
   {
   public:
      static LogRegistry& instance()
      {
         // Never destroyed: loggers stay usable during static destruction.
         static LogRegistry* registry = new LogRegistry();
         return *registry;
      }

      Logger& get(std::string_view name)
      {
         std::lock_guard<std::mutex> lock(m_config);
         auto it = m_loggers.find(name);
         if (it == m_loggers.end()) {
            std::string key(name);
            std::unique_ptr<Logger> logger(new Logger(key, effectiveLevel(key)));
            it = m_loggers.emplace(std::move(key), std::move(logger)).first;
         }
         return *it->second;
      }

      void setRoot(LogLevel level)
      {
         std::lock_guard<std::mutex> lock(m_config);
         m_root = level;
         recompute();
      }

      LogLevel root()
      {
         std::lock_guard<std::mutex> lock(m_config);
         return m_root;
      }

      void setLevel(std::string_view name, LogLevel level)
      {
         std::lock_guard<std::mutex> lock(m_config);
         m_levels[std::string(name)] = level;
         recompute();
      }

      void clearLevel(std::string_view name)
      {
         std::lock_guard<std::mutex> lock(m_config);
         auto it = m_levels.find(name);
         if (it != m_levels.end())
            m_levels.erase(it);
         recompute();
      }

      void apply(const Spec& spec)
      {
         std::lock_guard<std::mutex> lock(m_config);
         if (spec.hasRoot)
            m_root = spec.root;
         for (const auto& l : spec.levels)
            m_levels[l.first] = l.second;
         recompute();
      }

      void resetConfig()
      {
         std::lock_guard<std::mutex> lock(m_config);
         m_root = LogLevel::Info;
         m_levels.clear();
         recompute();
      }

      void addSink(std::shared_ptr<LogSink> sink)
      {
         if (!sink)
            return;
         std::lock_guard<std::mutex> lock(m_sinkMutex);
         m_sinks.push_back(std::move(sink));
      }

      void setSinks(std::vector<std::shared_ptr<LogSink>> sinks)
      {
         std::vector<std::shared_ptr<LogSink>> old;
         {
            std::lock_guard<std::mutex> lock(m_sinkMutex);
            old.swap(m_sinks);
            for (auto& s : sinks)
               if (s)
                  m_sinks.push_back(std::move(s));
         }
         // old sinks are released outside the lock
      }

      void dispatch(const LogRecord& record)
      {
         std::lock_guard<std::mutex> lock(m_sinkMutex);
         for (const auto& sink : m_sinks) {
            try {
               sink->write(record);
            } catch (...) {
               // A failing sink must never take the caller down or starve other sinks.
            }
         }
      }

      void flush()
      {
         std::lock_guard<std::mutex> lock(m_sinkMutex);
         for (const auto& sink : m_sinks) {
            try {
               sink->flush();
            } catch (...) {
            }
         }
      }

   private:
      LogRegistry()
      {
         m_sinks.push_back(std::make_shared<ConsoleSink>());
         if (const char* env = std::getenv("NANOGEAR_LOG")) {
            try {
               Spec spec = parseSpec(env);
               if (spec.hasRoot)
                  m_root = spec.root;
               for (const auto& l : spec.levels)
                  m_levels[l.first] = l.second;
            } catch (const std::exception& e) {
               std::fprintf(stderr, "nanogear: ignoring invalid NANOGEAR_LOG: %s\n", e.what());
            }
         }
      }

      /*! Most specific configured level: exact name, then each dotted ancestor, then root. */
      LogLevel effectiveLevel(std::string_view name) const
      {
         while (true) {
            auto it = m_levels.find(name);
            if (it != m_levels.end())
               return it->second;
            size_t dot = name.rfind('.');
            if (dot == std::string_view::npos)
               return m_root;
            name = name.substr(0, dot);
         }
      }

      void recompute()
      {
         for (auto& entry : m_loggers)
            entry.second->m_level.store(static_cast<int>(effectiveLevel(entry.first)), std::memory_order_relaxed);
      }

      std::mutex m_config;
      std::map<std::string, std::unique_ptr<Logger>, std::less<>> m_loggers;
      std::map<std::string, LogLevel, std::less<>> m_levels;
      LogLevel m_root = LogLevel::Info;

      std::mutex m_sinkMutex;
      std::vector<std::shared_ptr<LogSink>> m_sinks;
   };

   // ------------------------------------------------------------------
   // Logger / Log
   // ------------------------------------------------------------------

   Logger::Logger(std::string name, LogLevel level) :
      m_name(std::move(name)), m_level(static_cast<int>(level))
   {
   }

   void Logger::log(LogLevel level, std::string_view message, const char* file, int line) const
   {
      if (!enabled(level))
         return;
      LogRecord record{level, m_name, message, std::chrono::system_clock::now(),
                       currentThreadNumber(), file, line};
      LogRegistry::instance().dispatch(record);
   }

   void Logger::vlogf(LogLevel level, const char* file, int line, fmt::string_view format, fmt::format_args args) const
   {
      if (!enabled(level))
         return;
      fmt::memory_buffer buffer;
      try {
         fmt::vformat_to(fmt::appender(buffer), format, args);
      } catch (const std::exception& e) {
         // A bad runtime format string or a throwing formatter must not take the caller down.
         buffer.clear();
         fmt::format_to(fmt::appender(buffer), "[log format error: {}] {}", e.what(), format);
      }
      log(level, std::string_view(buffer.data(), buffer.size()), file, line);
   }

   Logger& Log::get(std::string_view name) { return LogRegistry::instance().get(name); }

   void Log::setLevel(LogLevel level) { LogRegistry::instance().setRoot(level); }

   void Log::setLevel(std::string_view name, LogLevel level) { LogRegistry::instance().setLevel(name, level); }

   void Log::clearLevel(std::string_view name) { LogRegistry::instance().clearLevel(name); }

   LogLevel Log::level() { return LogRegistry::instance().root(); }

   void Log::configure(std::string_view spec)
   {
      Spec parsed = parseSpec(spec); // throws before anything changes
      LogRegistry::instance().apply(parsed);
   }

   void Log::addSink(std::shared_ptr<LogSink> sink) { LogRegistry::instance().addSink(std::move(sink)); }

   void Log::setSink(std::shared_ptr<LogSink> sink)
   {
      std::vector<std::shared_ptr<LogSink>> sinks;
      sinks.push_back(std::move(sink));
      LogRegistry::instance().setSinks(std::move(sinks));
   }

   void Log::clearSinks() { LogRegistry::instance().setSinks({}); }

   void Log::flush() { LogRegistry::instance().flush(); }

   void Log::reset()
   {
      LogRegistry::instance().resetConfig();
      setSink(std::make_shared<ConsoleSink>());
   }
}
