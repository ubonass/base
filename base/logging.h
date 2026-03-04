#ifndef BASE_LOGGING_H
#define BASE_LOGGING_H

#include <fmt/format.h>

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

#endif  // BASE_LOGGING_H
