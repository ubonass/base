#include "logging.h"

#include <fmt/format.h>

#include <atomic>
#include <cstring>

namespace base {

namespace {
std::atomic<LogCallback> g_log_callback{nullptr};
}  // namespace

void SetLogCallback(LogCallback callback) {
  g_log_callback.store(callback, std::memory_order_release);
}

namespace internal {

// Return the filename portion of the path (the part after the last slash).
const char* FilenameFromPath(const char* file) {
  const char* end1 = ::strrchr(file, '/');
  const char* end2 = ::strrchr(file, '\\');
  if (!end1 && !end2)
    return file;
  return (end1 > end2) ? end1 + 1 : end2 + 1;
}

void LogMessage(LogLevel level, const char* message, bool flush) {
  auto cb = g_log_callback.load(std::memory_order_acquire);
  if (cb) {
    // No location available (used by checks.cc which embeds location in the
    // message text itself). Pass empty strings so the callback can detect
    // the no-location case and skip the "(file:line func): " prefix.
    cb(level, "", 0, "", message, flush);
  }
}

void LogMessage(LogLevel level,
                const char* file,
                int line,
                const char* func,
                const char* message,
                bool flush) {
  auto cb = g_log_callback.load(std::memory_order_acquire);
  if (cb) {
    // Format: "(filename:line func): message"
    // std::string full =
    //     fmt::format("({}:{} {}): {}", FilenameFromPath(file), line, func,
    //     message);
    cb(level, FilenameFromPath(file), line, func, message, flush);
  }
}

}  // namespace internal

}  // namespace base
