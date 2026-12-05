/*
 * Nanogear - C++ web development framework
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 */

#ifndef NANOGEAR_LOGGER_H
#define NANOGEAR_LOGGER_H

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <ostream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>

/*!
 * \file logger.h
 * \brief Framework-wide logging.
 *
 * Loggers are named in a dotted hierarchy ("nanogear.http.access"). A level
 * set on a name applies to it and every name below it, unless overridden
 * more specifically. Records go to a set of sinks shared by all loggers.
 *
 * \code
 *   static nanogear::Logger& log = nanogear::Log::get("myapp.orders");
 *   NG_LOG_INFO(log, "created order {} for {}", id, customer);
 *   log.warn("retrying {1} in {0}ms", delay, id);
 *
 *   nanogear::Log::configure("info,nanogear.http=debug,nanogear.http.access=off");
 *   nanogear::Log::addSink(std::make_shared<nanogear::FileSink>("/var/log/myapp.log"));
 * \endcode
 *
 * Messages are formatted with {fmt} (the same syntax as C++20 std::format), and
 * format strings are checked at compile time. To log a type that only has an
 * operator<<, include <fmt/ostream.h> and wrap the argument in fmt::streamed().
 *
 * Without configuration, Info and above go to stderr. The NANOGEAR_LOG
 * environment variable, if set, is applied (as by Log::configure()) the first
 * time logging is used.
 *
 * Everything here is thread-safe. Sinks are called one record at a time, so
 * sink implementations need no locking of their own.
 */

namespace nanogear
{
   enum class LogLevel : int
   {
      Trace = 0,
      Debug,
      Info,
      Warn,
      Error,
      Off
   };

   /*! \return "TRACE", "DEBUG", "INFO", "WARN", "ERROR" or "OFF" */
   const char* logLevelName(LogLevel level);

   inline std::ostream& operator<<(std::ostream& os, LogLevel level) { return os << logLevelName(level); }

   /*! Lets {fmt} format a LogLevel as its name. */
   inline const char* format_as(LogLevel level) { return logLevelName(level); }

   /*! Parse a level name, case-insensitively ("warning" is accepted too). */
   bool parseLogLevel(std::string_view name, LogLevel& level);

   /*! One log event, as handed to sinks. Views are valid only during LogSink::write(). */
   struct LogRecord
   {
      LogLevel level;
      std::string_view logger;
      std::string_view message;
      std::chrono::system_clock::time_point time;
      unsigned thread;      //!< small per-process thread number (1 = first thread that logged)
      const char* file;     //!< source file, or nullptr
      int line;
   };

   using LogFormatter = std::function<std::string(const LogRecord&)>;

   /*! "2026-12-04T09:15:02.123Z INFO  [nanogear.http] (T1) message" */
   std::string defaultLogFormat(const LogRecord& record);

   /*!
    * \class LogSink
    * \brief Destination for log records.
    */
   class LogSink
   {
   public:
      explicit LogSink(LogFormatter formatter = defaultLogFormat);
      virtual ~LogSink() = default;

      /*! Called with records one at a time (never concurrently). */
      virtual void write(const LogRecord& record) = 0;

      virtual void flush() {}

   protected:
      std::string format(const LogRecord& record) const { return m_formatter(record); }

   private:
      LogFormatter m_formatter;
   };

   /*! Writes to stderr, coloured by level when stderr is a terminal (or when forced). */
   class ConsoleSink : public LogSink
   {
   public:
      enum class Colour { Auto, Always, Never };

      explicit ConsoleSink(Colour colour = Colour::Auto, LogFormatter formatter = defaultLogFormat);
      void write(const LogRecord& record) override;
      void flush() override;

   private:
      bool m_colour;
   };

   /*! Writes to any std::ostream, which must outlive the sink. */
   class StreamSink : public LogSink
   {
   public:
      explicit StreamSink(std::ostream& stream, LogFormatter formatter = defaultLogFormat);
      void write(const LogRecord& record) override;
      void flush() override;

   private:
      std::ostream& m_stream;
   };

   /*!
    * Appends to a file, flushing every record. Call reopen() after the file
    * has been rotated away (e.g. from a SIGHUP handler's follow-up).
    */
   class FileSink : public LogSink
   {
   public:
      /*! \throws std::system_error if the file can't be opened */
      explicit FileSink(std::string path, LogFormatter formatter = defaultLogFormat);
      void write(const LogRecord& record) override;
      void flush() override;

      /*! Close and reopen the path. Thread-safe. \throws std::system_error */
      void reopen();

      const std::string& path() const { return m_path; }

   private:
      void open();

      std::string m_path;
      std::mutex m_mutex;
      std::ofstream m_file;
   };

   /*! Forwards each record and its formatted text to a function: a bridge to syslog, spdlog, ... */
   class CallbackSink : public LogSink
   {
   public:
      using Callback = std::function<void(const LogRecord& record, const std::string& formatted)>;

      explicit CallbackSink(Callback callback, LogFormatter formatter = defaultLogFormat);
      void write(const LogRecord& record) override;

   private:
      Callback m_callback;
   };

   /*! Keeps records in memory; meant for tests. */
   class MemorySink : public LogSink
   {
   public:
      struct Entry
      {
         LogLevel level;
         std::string logger;
         std::string message;
         std::string formatted;
      };

      explicit MemorySink(LogFormatter formatter = defaultLogFormat);
      void write(const LogRecord& record) override;

      std::vector<Entry> entries() const;
      std::size_t size() const;
      /*! \return true if any message contains text (optionally restricted to a logger name) */
      bool contains(std::string_view text, std::string_view logger = std::string_view()) const;
      void clear();

   private:
      mutable std::mutex m_mutex;
      std::vector<Entry> m_entries;
   };

   class LogRegistry;

   /*!
    * \class Logger
    * \brief A named logging channel. Obtain with Log::get(); references stay valid forever.
    */
   class Logger
   {
   public:
      const std::string& name() const { return m_name; }

      /*! Cheap: one relaxed atomic load. */
      bool enabled(LogLevel level) const
      {
         return static_cast<int>(level) >= m_level.load(std::memory_order_relaxed) && level != LogLevel::Off;
      }

      /*! \return the effective level after applying the configured hierarchy */
      LogLevel level() const { return static_cast<LogLevel>(m_level.load(std::memory_order_relaxed)); }

      /*! Log message as is (no formatting). */
      void log(LogLevel level, std::string_view message, const char* file = nullptr, int line = 0) const;

      /*! Format with {fmt} and log. Formatting only happens when level is enabled. */
      template <typename... Args>
      void logf(LogLevel level, const char* file, int line, fmt::format_string<Args...> format, Args&&... args) const
      {
         if (enabled(level))
            vlogf(level, file, line, format.get(), fmt::make_format_args(args...));
      }

      /*! Type-erased form of logf(). */
      void vlogf(LogLevel level, const char* file, int line, fmt::string_view format, fmt::format_args args) const;

      template <typename... Args>
      void trace(fmt::format_string<Args...> f, Args&&... args) const { logf(LogLevel::Trace, nullptr, 0, f, std::forward<Args>(args)...); }
      template <typename... Args>
      void debug(fmt::format_string<Args...> f, Args&&... args) const { logf(LogLevel::Debug, nullptr, 0, f, std::forward<Args>(args)...); }
      template <typename... Args>
      void info(fmt::format_string<Args...> f, Args&&... args) const  { logf(LogLevel::Info, nullptr, 0, f, std::forward<Args>(args)...); }
      template <typename... Args>
      void warn(fmt::format_string<Args...> f, Args&&... args) const  { logf(LogLevel::Warn, nullptr, 0, f, std::forward<Args>(args)...); }
      template <typename... Args>
      void error(fmt::format_string<Args...> f, Args&&... args) const { logf(LogLevel::Error, nullptr, 0, f, std::forward<Args>(args)...); }

      Logger(const Logger&) = delete;
      Logger& operator=(const Logger&) = delete;

   private:
      friend class LogRegistry;
      explicit Logger(std::string name, LogLevel level);

      std::string m_name;
      std::atomic<int> m_level;
   };

   /*!
    * \class Log
    * \brief Global logging configuration.
    */
   class Log
   {
   public:
      /*! \return the logger with this name, creating it on first use */
      static Logger& get(std::string_view name);

      /*! Set the root level (applies wherever no more specific level is set). */
      static void setLevel(LogLevel level);

      /*! Set the level of name and all loggers below it ("a.b" covers "a.b.c", not "a.bc"). */
      static void setLevel(std::string_view name, LogLevel level);

      /*! Remove a level set for name, so it inherits again. */
      static void clearLevel(std::string_view name);

      /*! \return the root level */
      static LogLevel level();

      /*!
       * Apply a spec such as "warn,nanogear.http=debug,myapp=trace": a bare
       * level sets the root, name=level sets a logger subtree. The whole spec
       * is validated before anything changes.
       * \throws std::invalid_argument on a malformed spec
       */
      static void configure(std::string_view spec);

      static void addSink(std::shared_ptr<LogSink> sink);

      /*! Replace all sinks with this one. */
      static void setSink(std::shared_ptr<LogSink> sink);

      /*! Remove all sinks: records are discarded. */
      static void clearSinks();

      static void flush();

      /*! Restore the defaults: root Info, no per-logger levels, a single ConsoleSink. */
      static void reset();
   };
}

/*!
 * Levels below this are compiled out entirely: e.g. -DNANOGEAR_LOG_COMPILE_LEVEL=2
 * removes Trace and Debug statements from a release build.
 */
#ifndef NANOGEAR_LOG_COMPILE_LEVEL
#define NANOGEAR_LOG_COMPILE_LEVEL 0
#endif

/*!
 * NG_LOG(logger, level, "format {}", args...); records the source location, and
 * the arguments are only evaluated when the level is enabled.
 */
#define NG_LOG(logger, level, ...)                                                                \
   do {                                                                                           \
      if (static_cast<int>(level) >= NANOGEAR_LOG_COMPILE_LEVEL && (logger).enabled(level))       \
         (logger).logf((level), __FILE__, __LINE__, __VA_ARGS__);                                 \
   } while (0)

#define NG_LOG_TRACE(logger, ...) NG_LOG(logger, ::nanogear::LogLevel::Trace, __VA_ARGS__)
#define NG_LOG_DEBUG(logger, ...) NG_LOG(logger, ::nanogear::LogLevel::Debug, __VA_ARGS__)
#define NG_LOG_INFO(logger, ...)  NG_LOG(logger, ::nanogear::LogLevel::Info, __VA_ARGS__)
#define NG_LOG_WARN(logger, ...)  NG_LOG(logger, ::nanogear::LogLevel::Warn, __VA_ARGS__)
#define NG_LOG_ERROR(logger, ...) NG_LOG(logger, ::nanogear::LogLevel::Error, __VA_ARGS__)

#endif
