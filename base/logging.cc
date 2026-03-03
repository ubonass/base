#include "logging.h"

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

// Return the filename portion of the string (that following the last slash).
const char* FilenameFromPath(const char* file) {
  const char* end1 = ::strrchr(file, '/');
  const char* end2 = ::strrchr(file, '\\');
  if (!end1 && !end2)
    return file;
  else
    return (end1 > end2) ? end1 + 1 : end2 + 1;
}

void LogMessage(LogLevel level, const char* message, bool flush) {
  // Load into a local to avoid a race between the null-check and the call.
  auto cb = g_log_callback.load(std::memory_order_acquire);
  if (cb) {
    cb(level, message, flush);
  }
}

}  // namespace internal

}  // namespace base