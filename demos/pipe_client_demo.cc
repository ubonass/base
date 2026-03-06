// demos/pipe_client_demo.cc
//
// Demonstrates PipeClient: connects to the "AegixDemo" named pipe served by
// pipe_server_demo.exe, sends 5 numbered requests, prints each echoed
// response, and then exits cleanly.
//
// Run pipe_server_demo.exe first, then this executable in a separate console.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "base/logging.h"
#include "core/pipe.h"

// ---------------------------------------------------------------------------
// Shared message layout (must match pipe_server_demo.cc)
// ---------------------------------------------------------------------------

struct Request {
  uint32_t id;
  char message[60];
};

struct Response {
  uint32_t id;
  char result[60];
};

// ---------------------------------------------------------------------------
// Console log handler
// ---------------------------------------------------------------------------

static void ConsoleLogger(base::LogLevel level,
                          const char* file,
                          int line,
                          const char* func,
                          const char* message,
                          bool /*flush*/) {
  const char* prefix = "INFO ";
  switch (level) {
    case base::LogLevel::kTrace:
      prefix = "TRACE";
      break;
    case base::LogLevel::kDebug:
      prefix = "DEBUG";
      break;
    case base::LogLevel::kInfo:
      prefix = "INFO ";
      break;
    case base::LogLevel::kWarning:
      prefix = "WARN ";
      break;
    case base::LogLevel::kError:
      prefix = "ERROR";
      break;
  }
  if (file && file[0]) {
    std::printf("[%s] (%s:%d %s): %s\n", prefix, file, line, func, message);
  } else {
    std::printf("[%s] %s\n", prefix, message);
  }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main() {
  base::SetLogCallback(ConsoleLogger);

  // The handler runs on a background thread. Use an atomic flag so main()
  // can wait for it to finish before calling Stop().
  std::atomic<bool> done{false};

  core::PipeClient client;

  // server_ready is nullptr: the server lives in a separate process, so
  // PipeClient will retry Connect() with a short back-off until it succeeds.
  bool ok = client.Start(
      "AegixDemo", core::Pipe::Direction::kBidirectional,
      /*server_ready=*/nullptr, [&done](core::Pipe& pipe) -> bool {
        LOGI("[Client] Connected to server!");

        for (uint32_t i = 1; i <= 5; ++i) {
          Request req{};
          req.id = i;
          std::snprintf(req.message, sizeof(req.message),
                        "Hello from client (msg %u)", i);

          if (!pipe.Write(req)) {
            LOGE("[Client] Write failed at message {}", i);
            break;
          }

          Response resp{};
          if (!pipe.Read(&resp)) {
            LOGE("[Client] Read failed at message {}", i);
            break;
          }

          LOGI("[Client] Server replied [id={}]: {}", resp.id, resp.result);

          std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }

        LOGI("[Client] Done. Disconnecting.");
        done = true;
        return false;  // do not reconnect
      });

  if (!ok) {
    LOGE("[Client] Failed to start PipeClient");
    return 1;
  }

  // Wait for the handler to finish naturally (or for a 30-second safety
  // timeout in case the server is unreachable).
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!done && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  client.Stop();
  LOGI("[Client] Exiting.");
  return 0;
}
