#include "logging.h"

#include <atomic>

namespace aegix::base {

namespace {
std::atomic<LogCallback> g_log_callback{nullptr};
}  // namespace

void SetLogCallback(LogCallback callback) {
  g_log_callback.store(callback, std::memory_order_release);
}

namespace internal {
void LogMessage(LogLevel level, const char* message) {
  // Load into a local to avoid a race between the null-check and the call.
  auto cb = g_log_callback.load(std::memory_order_acquire);
  if (cb) {
    cb(level, message);
  }
}

}  // namespace internal

}  // namespace aegix::base