
#include <iostream>

#include "checks.h"
#include "logging.h"


#if defined(__OS_WIN__)
#include <windows.h>
#endif

namespace {

const char* ToString(base::LogLevel level) {
  switch (level) {
    case base::LogLevel::kTrace:
      return "TRACE";
    case base::LogLevel::kDebug:
      return "DEBUG";
    case base::LogLevel::kInfo:
      return "INFO ";
    case base::LogLevel::kWarning:
      return "WARN ";
    case base::LogLevel::kError:
      return "ERROR";
  }
  return "?????";
}

void ConsoleLogger(base::LogLevel level, const char* message, bool flush) {
  std::cout << "[" << ToString(level) << "] " << message << '\n';
  // if (flush) {
  //   std::cout.flush();
  // }
}

void StderrLogger(base::LogLevel level, const char* message, bool flush) {
  std::fprintf(stderr, "[%s](stderr) %s\n", ToString(level), message);
  // if (flush) {
  //   fflush(stderr);
  // }
}

}  // namespace

int main() {
  // ------------------------------------------------------------------
  // Demo 1: every log level
  // ------------------------------------------------------------------
  std::cout << "=== Demo 1: All log levels ===\n";
  base::SetLogCallback(ConsoleLogger);

  base::logTrace("Trace - finest granularity");
  base::logDebug("Debug - diagnostic detail");
  base::logInfo("Info  - normal operation");
  base::logWarning("Warning - something looks off");
  base::logError("Error - something went wrong");

  // ------------------------------------------------------------------
  // Demo 2: {} placeholders
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 2: {} placeholders ===\n";

  base::logInfo("Loaded {}: code={}, ratio={}", "module_x", 42, 0.75);
  base::logWarning("Retry {}/{} after {:.1f} ms", 3, 5, 12.5);
  base::logError("Handle open failed: {:#010x}", 0xC0000005u);

  // ------------------------------------------------------------------
  // Demo 3: fmt format specifiers
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 3: fmt format specifiers ===\n";
#if defined(__OS_WIN__)
  base::logDebug("pid={:5}  tid={:5}", GetCurrentProcessId(),
                 GetCurrentThreadId());
#endif
  base::logInfo("pi = {:.4f}", 3.14159265);
  base::logInfo("hex = {:08x}  oct = {:o}", 255, 255);

  // ------------------------------------------------------------------
  // Demo 4: replace callback at runtime
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 4: Replacing callback at runtime ===\n";

  base::SetLogCallback(StderrLogger);
  base::logInfo("This line is routed to stderr via the new callback");
  base::logError("Error also via stderr callback");

  // ------------------------------------------------------------------
  // Demo 5: null callback silences all output
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 5: Null callback silences output ===\n";
  base::SetLogCallback(nullptr);
  base::logError("This message is silenced - you will NOT see it");
  std::cout << "(no log line above - callback is null)\n";

  DCHECK(false) << "Check Error If Debug mode....\n";  // This will not print anything in release mode, but will print an error message in debug mode.

  // ------------------------------------------------------------------
  // Restore and wrap up
  // ------------------------------------------------------------------
  base::SetLogCallback(ConsoleLogger);
  base::logInfo("Callback restored - logging is active again");

  return 0;
}
