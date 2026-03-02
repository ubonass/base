#include <windows.h>

#include <iostream>

#include "aegix_base/logging.h"

namespace {

const char* ToString(aegix::base::LogLevel level) {
  switch (level) {
    case aegix::base::LogLevel::kTrace:
      return "TRACE";
    case aegix::base::LogLevel::kDebug:
      return "DEBUG";
    case aegix::base::LogLevel::kInfo:
      return "INFO ";
    case aegix::base::LogLevel::kWarning:
      return "WARN ";
    case aegix::base::LogLevel::kError:
      return "ERROR";
  }
  return "?????";
}

void ConsoleLogger(aegix::base::LogLevel level, const char* message) {
  std::cout << "[" << ToString(level) << "] " << message << '\n';
}

void StderrLogger(aegix::base::LogLevel level, const char* message) {
  std::fprintf(stderr, "[%s](stderr) %s\n", ToString(level), message);
}

}  // namespace

int main() {
  // ------------------------------------------------------------------
  // Demo 1: every log level
  // ------------------------------------------------------------------
  std::cout << "=== Demo 1: All log levels ===\n";
  aegix::base::SetLogCallback(ConsoleLogger);

  aegix::base::logTrace("Trace - finest granularity");
  aegix::base::logDebug("Debug - diagnostic detail");
  aegix::base::logInfo("Info  - normal operation");
  aegix::base::logWarning("Warning - something looks off");
  aegix::base::logError("Error - something went wrong");

  // ------------------------------------------------------------------
  // Demo 2: {} placeholders
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 2: {} placeholders ===\n";

  aegix::base::logInfo("Loaded {}: code={}, ratio={}", "module_x", 42, 0.75);
  aegix::base::logWarning("Retry {}/{} after {:.1f} ms", 3, 5, 12.5);
  aegix::base::logError("Handle open failed: {:#010x}", 0xC0000005u);

  // ------------------------------------------------------------------
  // Demo 3: fmt format specifiers
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 3: fmt format specifiers ===\n";

  aegix::base::logDebug("pid={:5}  tid={:5}", GetCurrentProcessId(),
                        GetCurrentThreadId());
  aegix::base::logInfo("pi = {:.4f}", 3.14159265);
  aegix::base::logInfo("hex = {:08x}  oct = {:o}", 255, 255);

  // ------------------------------------------------------------------
  // Demo 4: replace callback at runtime
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 4: Replacing callback at runtime ===\n";

  aegix::base::SetLogCallback(StderrLogger);
  aegix::base::logInfo("This line is routed to stderr via the new callback");
  aegix::base::logError("Error also via stderr callback");

  // ------------------------------------------------------------------
  // Demo 5: null callback silences all output
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 5: Null callback silences output ===\n";
  aegix::base::SetLogCallback(nullptr);
  aegix::base::logError("This message is silenced - you will NOT see it");
  std::cout << "(no log line above - callback is null)\n";

  // ------------------------------------------------------------------
  // Restore and wrap up
  // ------------------------------------------------------------------
  aegix::base::SetLogCallback(ConsoleLogger);
  aegix::base::logInfo("Callback restored - logging is active again");

  return 0;
}
