// demos/pipe_server_demo.cc
//
// Demonstrates PipeServer: listens on a named pipe "AegixDemo", accepts
// multiple clients sequentially, and echoes every Request back as a Response.
//
// Build and run this executable first, then run pipe_client_demo.exe in a
// separate console.  Press Ctrl+C to shut the server down.

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

#include "base/logging.h"
#include "core/pipe.h"

// ---------------------------------------------------------------------------
// Shared message layout (must match pipe_client_demo.cc)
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
// Graceful shutdown via Ctrl+C
// ---------------------------------------------------------------------------

static std::atomic<bool> g_running{true};

static void OnSignal(int /*sig*/) {
  g_running = false;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main() {
  base::SetLogCallback(ConsoleLogger);

  std::signal(SIGINT, OnSignal);

  core::PipeServer server;

  bool ok = server.Start("AegixDemo", core::Pipe::Direction::kBidirectional,
                         [](core::Pipe& pipe, uint32_t instance_id) {
                           LOGI("[Server] Client {} connected", instance_id);

                           Request req{};
                           while (pipe.Read(&req)) {
                             LOGI("[Server] Client {} says (id={}): {}",
                                  instance_id, req.id, req.message);

                             Response resp{};
                             resp.id = req.id;
                             std::snprintf(resp.result, sizeof(resp.result),
                                           "Echo: %s", req.message);

                             if (!pipe.Write(resp)) {
                               LOGE("[Server] Write failed for client {}",
                                    instance_id);
                               break;
                             }
                           }

                           LOGI("[Server] Client {} disconnected", instance_id);
                         });

  if (!ok) {
    LOGE("[Server] Failed to start PipeServer");
    return 1;
  }

  LOGI("[Server] Listening on pipe 'AegixDemo'. Press Ctrl+C to stop.");

  while (g_running) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  LOGI("[Server] Shutting down...");
  server.Stop();
  LOGI("[Server] Stopped.");
  return 0;
}
