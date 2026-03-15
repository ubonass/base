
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

class ConsoleLogger : public base::ILogCallback {
 public:
  void OnLogMessage(base::LogLevel level,
                    const char* file,
                    int line,
                    const char* func,
                    const char* message,
                    bool /*flush*/) override {
    std::cout << "[" << ToString(level) << "] (" << file << ":" << line << " "
              << func << "): " << message << '\n';
  }

  void OnLogMessage(base::LogLevel level,
                    const char* message,
                    bool /*flush*/) override {
    std::cout << "[" << ToString(level) << "] " << message << '\n';
  }
};

class StderrLogger : public base::ILogCallback {
 public:
  void OnLogMessage(base::LogLevel level,
                    const char* file,
                    int line,
                    const char* func,
                    const char* message,
                    bool /*flush*/) override {
    std::fprintf(stderr, "[%s](stderr) (%s:%d %s): %s\n", ToString(level),
                 file, line, func, message);
  }

  void OnLogMessage(base::LogLevel level,
                    const char* message,
                    bool /*flush*/) override {
    std::fprintf(stderr, "[%s](stderr) %s\n", ToString(level), message);
  }
};

}  // namespace

int main() {
  ConsoleLogger console_logger;
  StderrLogger stderr_logger;

  // ------------------------------------------------------------------
  // Demo 1: every log level
  // ------------------------------------------------------------------
  std::cout << "=== Demo 1: All log levels ===\n";
  base::SetLogCallback(&console_logger);

  LOGT("Trace - finest granularity");
  LOGD("Debug - diagnostic detail");
  LOGI("Info  - normal operation");
  LOGW("Warning - something looks off");
  LOGE("Error - something went wrong");

  // ------------------------------------------------------------------
  // Demo 2: {} placeholders
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 2: {} placeholders ===\n";

  LOGI("Loaded {}: code={}, ratio={}", "module_x", 42, 0.75);
  LOGW("Retry {}/{} after {:.1f} ms", 3, 5, 12.5);
  LOGE("Handle open failed: {:#010x}", 0xC0000005u);

  // ------------------------------------------------------------------
  // Demo 3: fmt format specifiers
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 3: fmt format specifiers ===\n";
#if defined(__OS_WIN__)
  LOGD("pid={:5}  tid={:5}", GetCurrentProcessId(),
                 GetCurrentThreadId());
#endif
  LOGI("pi = {:.4f}", 3.14159265);
  LOGI("hex = {:08x}  oct = {:o}", 255, 255);

  // ------------------------------------------------------------------
  // Demo 4: replace callback at runtime
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 4: Replacing callback at runtime ===\n";

  base::SetLogCallback(&stderr_logger);
  LOGI("This line is routed to stderr via the new callback");
  LOGE("Error also via stderr callback");

  // ------------------------------------------------------------------
  // Demo 5: null callback silences all output
  // ------------------------------------------------------------------
  std::cout << "\n=== Demo 5: Null callback silences output ===\n";
  base::SetLogCallback(nullptr);
  LOGE("This message is silenced - you will NOT see it");
  std::cout << "(no log line above - callback is null)\n";

  DCHECK(false) << "Check Error If Debug mode....\n";  // This will not print anything in release mode, but will print an error message in debug mode.

  // ------------------------------------------------------------------
  // Restore and wrap up
  // ------------------------------------------------------------------
  base::SetLogCallback(&console_logger);
  LOGI("Callback restored - logging is active again");

  return 0;
}
