#ifndef BASE_LOGGING_H
#define BASE_LOGGING_H

#include <fmt/format.h>

#include <atomic>
#include <sstream>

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

// Callback type invoked by hook_core when an error is logged.
// The message is already fully formatted; the callback just needs to output it.
using LogCallback = void (*)(LogLevel level, const char* message, bool flush);

// Register (or replace) the log handler used by hook_core.
// Pass nullptr to silence all log output (the default).
void SetLogCallback(LogCallback callback);

namespace internal {
const char* FilenameFromPath(const char* file);
// Dispatch a pre-formatted error message to the registered callback.
void LogMessage(LogLevel level, const char* message, bool flush = false);

// ---------------------------------------------------------------------------
// LogStream: collects << fragments into a buffer and dispatches on destruction.
// When active is false every operator<< is a no-op and the destructor is
// silent.
// ---------------------------------------------------------------------------
class LogStream {
 public:
  LogStream(LogLevel level, bool active) : level_(level), active_(active) {}

  ~LogStream() {
    if (active_)
      LogMessage(level_, buf_.str().c_str());
  }

  // Move-only: transfer ownership so the moved-from object does not
  // double-flush.
  LogStream(LogStream&& o) noexcept
      : level_(o.level_), active_(o.active_), buf_(std::move(o.buf_)) {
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
  std::ostringstream buf_;
};

}  // namespace internal

// Core: format and dispatch a message at the specified level.
// Supports "{}" placeholders and fmt format specifiers: {:.2f}, {:08x}, etc.
template <LogLevel kLevel, typename... Args>
void Log(fmt::format_string<Args...> fmt_str, Args&&... args) {
  internal::LogMessage(
      kLevel, fmt::format(fmt_str, std::forward<Args>(args)...).c_str());
}

template <typename... Args>
void logError(fmt::format_string<Args...> fmt_str, Args&&... args) {
  Log<LogLevel::kError>(fmt_str, std::forward<Args>(args)...);
}

template <typename... Args>
void logWarning(fmt::format_string<Args...> fmt_str, Args&&... args) {
  Log<LogLevel::kWarning>(fmt_str, std::forward<Args>(args)...);
}

template <typename... Args>
void logInfo(fmt::format_string<Args...> fmt_str, Args&&... args) {
  Log<LogLevel::kInfo>(fmt_str, std::forward<Args>(args)...);
}

template <typename... Args>
void logDebug(fmt::format_string<Args...> fmt_str, Args&&... args) {
  Log<LogLevel::kDebug>(fmt_str, std::forward<Args>(args)...);
}

template <typename... Args>
void logTrace(fmt::format_string<Args...> fmt_str, Args&&... args) {
  Log<LogLevel::kTrace>(fmt_str, std::forward<Args>(args)...);
}
}  // namespace base

// ---------------------------------------------------------------------------
// Convenience macros — thin wrappers around the typed log functions above.
// Usage: LOGE("load failed, error {}", GetLastError());
// ---------------------------------------------------------------------------
#define LOGT(...) base::logTrace(__VA_ARGS__)
#define LOGD(...) base::logDebug(__VA_ARGS__)
#define LOGI(...) base::logInfo(__VA_ARGS__)
#define LOGW(...) base::logWarning(__VA_ARGS__)
#define LOGE(...) base::logError(__VA_ARGS__)

// LOG_FIRST_N(Level, n): emit the log message only for the first n calls at
// this call site (thread-safe via std::atomic).  Supports << chaining:
//
//   LOG_FIRST_N(Warning, 5) << "socket " << fd << " error: " << status;
//
// Level must match base::LogLevel enum suffix: Trace, Debug, Info, Warning,
// Error. Each call site gets its own independent counter (one per lambda
// instantiation).
#define LOG_FIRST_N(level, n)                                       \
  []() -> base::internal::LogStream {                               \
    static std::atomic<int> _cnt{0};                                \
    return base::internal::LogStream(                               \
        level, _cnt.fetch_add(1, std::memory_order_relaxed) < (n)); \
  }()

#define LOGD_IF(condition, ...)  \
  if (condition) {               \
    base::logDebug(__VA_ARGS__); \
  }

#define LOGI_IF(condition, ...) \
  if (condition) {              \
    base::logInfo(__VA_ARGS__); \
  }

#define LOGW_IF(condition, ...)    \
  if (condition) {                 \
    base::logWarning(__VA_ARGS__); \
  }

#define LOGE_IF(condition, ...)  \
  if (condition) {               \
    base::logError(__VA_ARGS__); \
  }

#endif  // BASE_LOGGING_H
