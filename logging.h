#ifndef BASE_LOGGING_H
#define BASE_LOGGING_H

#include <fmt/format.h>

#include <atomic>
#include <sstream>

// When absl::string_view is NOT an alias of std::string_view (e.g. GCC 6
// where <string_view> doesn't exist), fmt doesn't know how to format it.
// Provide a specialization so LOGX("{}", some_absl_string_view) compiles.
#include "absl/strings/string_view.h"
#ifndef ABSL_USES_STD_STRING_VIEW
FMT_BEGIN_NAMESPACE
template <>
struct formatter<absl::string_view> : formatter<string_view> {
  template <typename FormatContext>
  auto format(absl::string_view sv, FormatContext& ctx) const
      -> decltype(ctx.out()) {
    return formatter<string_view>::format(
        string_view(sv.data(), sv.size()), ctx);
  }
};
FMT_END_NAMESPACE
#endif  // !ABSL_USES_STD_STRING_VIEW

namespace base {

enum class LogLevel {
  kTrace,
  kDebug,
  kInfo,
  kWarning,
  kError,
};

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

// Interface invoked by the log system when a message is dispatched.
class ILogCallback {
 public:
  virtual ~ILogCallback() = default;

  // Called for messages that carry full source location (from LOGX macros).
  virtual void OnLogMessage(LogLevel level,
                            const char* file,
                            int line,
                            const char* func,
                            const char* message,
                            bool flush) {}

  // Called for messages without source location (e.g. from checks.cc).
  virtual void OnLogMessage(LogLevel level, const char* message, bool flush) {}
};

// Register (or replace) the log handler. Pass nullptr to silence all output.
void SetLogCallback(ILogCallback* callback);

// spdlog::level::level_enum ConvertLevel(LogLevel l) {
//   switch (l) {
//     case LogLevel::Info:
//       return spdlog::level::info;
//     case LogLevel::Warn:
//       return spdlog::level::warn;
//     case LogLevel::Error:
//       return spdlog::level::err;
//     case LogLevel::Debug:
//       return spdlog::level::debug;
//   }
//   return spdlog::level::info;
// }
// void OnLogMessageCallback(LogLevel level,
//                           const char* file,
//                           int line,
//                           const char* func,
//                           char* message,
//                           bool flush) {
//   auto logger = spdlog::default_logger();

//   logger->log(spdlog::source_loc{file, line, func}, ConvertLevel(level),
//   msg);
// }

namespace internal {

const char* FilenameFromPath(const char* file);

// Dispatch a pre-formatted message to the registered callback.
// No location prefix; used by checks.cc which embeds location in its own text.
void LogMessage(LogLevel level, const char* message, bool flush = false);

// Dispatch a pre-formatted message with a "(filename:line func): " prefix.
// Used by the LOGX macros.
void LogMessage(LogLevel level,
                const char* file,
                int line,
                const char* func,
                const char* message,
                bool flush = false);

// ---------------------------------------------------------------------------
// LogStream: collects << fragments into a buffer and dispatches on destruction.
// When active is false every operator<< is a no-op and the destructor is
// silent.
// ---------------------------------------------------------------------------
class LogStream {
 public:
  LogStream(LogLevel level,
            bool active,
            const char* file,
            int line,
            const char* func)
      : level_(level), active_(active), file_(file), line_(line), func_(func) {}

  ~LogStream() {
    if (active_)
      LogMessage(level_, file_, line_, func_, buf_.str().c_str());
  }

  // Move-only: transfer ownership so the moved-from object does not
  // double-flush.
  LogStream(LogStream&& o) noexcept
      : level_(o.level_),
        active_(o.active_),
        file_(o.file_),
        line_(o.line_),
        func_(o.func_),
        buf_(std::move(o.buf_)) {
    o.active_ = false;
  }
  LogStream(const LogStream&) = delete;
  LogStream& operator=(const LogStream&) = delete;

  template <typename T>
  LogStream& operator<<(const T& v) {
    if (active_)
      buf_ << v;
    return *this;
  }

 private:
  LogLevel level_;
  bool active_;
  const char* file_;
  int line_;
  const char* func_;
  std::ostringstream buf_;
};

}  // namespace internal

// Core: format and dispatch a message at the specified level with location.
// Supports "{}" placeholders and fmt format specifiers: {:.2f}, {:08x}, etc.
template <LogLevel kLevel, typename... Args>
void Log(const char* file,
         int line,
         const char* func,
         fmt::format_string<Args...> fmt_str,
         Args&&... args) {
  internal::LogMessage(
      kLevel, file, line, func,
      fmt::format(fmt_str, std::forward<Args>(args)...).c_str());
}

template <LogLevel kLevel, typename... Args>
void LogBase(fmt::format_string<Args...> fmt_str, Args&&... args) {
  internal::LogMessage(
      kLevel, fmt::format(fmt_str, std::forward<Args>(args)...).c_str());
}

}  // namespace base

// ---------------------------------------------------------------------------
// Convenience macros — automatically capture __FILE__, __LINE__, __func__.
// Usage: LOGE("load failed, error {}", GetLastError());
// Output: (pipe.cc:42 WriteBytes): load failed, error 5
// ---------------------------------------------------------------------------
#define LOGT(...) \
  base::Log<base::LogLevel::kTrace>(__FILE__, __LINE__, __func__, __VA_ARGS__)
#define LOGD(...) \
  base::Log<base::LogLevel::kDebug>(__FILE__, __LINE__, __func__, __VA_ARGS__)
#define LOGI(...) \
  base::Log<base::LogLevel::kInfo>(__FILE__, __LINE__, __func__, __VA_ARGS__)
#define LOGW(...) \
  base::Log<base::LogLevel::kWarning>(__FILE__, __LINE__, __func__, __VA_ARGS__)
#define LOGE(...) \
  base::Log<base::LogLevel::kError>(__FILE__, __LINE__, __func__, __VA_ARGS__)

// LOG_FIRST_N(Level, n): emit the log message only for the first n calls at
// this call site (thread-safe via std::atomic).  Supports << chaining:
//
//   LOG_FIRST_N(base::LogLevel::kWarning, 5) << "socket " << fd << " error";
//
// __FILE__, __LINE__, and __func__ are captured by value into the lambda so
// they resolve to the call site, not the lambda interior.
#define LOG_FIRST_N(level, n)                                                \
  [_f_ = __FILE__, _l_ = __LINE__,                                           \
   _fn_ = __func__]() -> base::internal::LogStream {                         \
    static std::atomic<int> _cnt{0};                                         \
    return base::internal::LogStream(                                        \
        level, _cnt.fetch_add(1, std::memory_order_relaxed) < (n), _f_, _l_, \
        _fn_);                                                               \
  }()

#define LOGD_IF(condition, ...)                                     \
  if (condition) {                                                  \
    base::Log<base::LogLevel::kDebug>(__FILE__, __LINE__, __func__, \
                                      __VA_ARGS__);                 \
  }

#define LOGI_IF(condition, ...)                                    \
  if (condition) {                                                 \
    base::Log<base::LogLevel::kInfo>(__FILE__, __LINE__, __func__, \
                                     __VA_ARGS__);                 \
  }

#define LOGW_IF(condition, ...)                                       \
  if (condition) {                                                    \
    base::Log<base::LogLevel::kWarning>(__FILE__, __LINE__, __func__, \
                                        __VA_ARGS__);                 \
  }

#define LOGE_IF(condition, ...)                                     \
  if (condition) {                                                  \
    base::Log<base::LogLevel::kError>(__FILE__, __LINE__, __func__, \
                                      __VA_ARGS__);                 \
  }

#endif  // BASE_LOGGING_H
