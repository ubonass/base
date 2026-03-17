// time_sync_server_sample.cc
//
// Demonstrates how to use base::TimeSyncServer to run a UDP time
// synchronization service.
//
// The server listens for NTP-style probe packets from TimeSyncClient
// instances and echoes each one back with server-side timestamps (t2, t3)
// filled in.  Clients use the four-timestamp exchange to compute and
// continuously refine their local-to-server clock offset.
//
// Usage
// -----
//   time_sync_server_sample [port]
//
//     port  UDP port to listen on (default: 9876)
//
// Press Ctrl+C to stop.
//
// Architecture
// ------------
//   main()
//     +-- TimeSyncServer (background thread) <- Run() blocks on select loop
//     +-- StatsReporter  (background thread) <- prints heartbeat every 5 s
//
// --------------------------------------------------------------------

#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <thread>

#include "logging.h"
#include "platform_thread.h"
#include "time_sync/time_sync_common.h"
#include "time_sync/time_sync_server.h"
#include "time_utils.h"

// --------------------------------------------------------------------
//  Signal handling
// --------------------------------------------------------------------

namespace {

std::atomic<bool> g_running{true};

void HandleSignal(int /*sig*/) {
  g_running = false;
}

void InstallSignalHandlers() {
#ifndef _WIN32
  std::signal(SIGINT, HandleSignal);
  std::signal(SIGTERM, HandleSignal);
#else
  // On Windows, Ctrl+C generates SIGINT which the CRT translates here.
  std::signal(SIGINT, HandleSignal);
#endif
}

// --------------------------------------------------------------------
//  StatsReporter
//
//  Runs on a background thread and periodically logs how long the server
//  has been running.
// --------------------------------------------------------------------
class StatsReporter {
 public:
  StatsReporter() : start_us_(base::CurrentTimeMicros()) {}

  void Start() {
    thread_ = base::PlatformThread::SpawnJoinable(
        [this]() mutable { Run(); }, "StatsReporter");
  }

  void Stop() { thread_.Finalize(); }

 private:
  void Run() {
    while (g_running) {
      std::this_thread::sleep_for(std::chrono::seconds(5));
      if (!g_running)
        break;
      int64_t elapsed_s = (base::CurrentTimeMicros() - start_us_) / 1'000'000;
      LOGI("[server] running for {} s - waiting for client probes", elapsed_s);
    }
  }

  int64_t start_us_;
  base::PlatformThread thread_;
};

}  // namespace

// --------------------------------------------------------------------
//  main
// --------------------------------------------------------------------

int main(int argc, char* argv[]) {
  uint16_t port = base::kSyncPort;
  if (argc >= 2) {
    int p = std::stoi(argv[1]);
    if (p < 1 || p > 65535) {
      std::cerr << "Invalid port: " << argv[1] << "\n";
      return 1;
    }
    port = static_cast<uint16_t>(p);
  }

  if (!base::InitializeSockets()) {
    LOGE("Failed to initialize sockets");
    return 1;
  }

  InstallSignalHandlers();

  std::cout << "+----------------------------------------------+\n"
            << "|      Time Sync Server  --  base library      |\n"
            << "+----------------------------------------------+\n"
            << "\n"
            << "  Protocol : UDP / NTP-style four-timestamp exchange\n"
            << "  Port     : " << port << "\n"
            << "\n"
            << "Press Ctrl+C to stop.\n\n";

  // Run the stats reporter in the background.
  StatsReporter stats;
  stats.Start();

  // TimeSyncServer::Run() blocks on a select() loop indefinitely.
  // When the user presses Ctrl+C, the signal handler sets g_running=false.
  // The server thread is detached, so the process exits cleanly when main()
  // returns after the g_running loop ends.
  {
    base::TimeSyncServer server(port);
    auto server_thread = base::PlatformThread::SpawnDetached(
        [&server]() mutable { server.Run(); }, "TimeSyncServer");

    while (g_running) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }

  stats.Stop();

  std::cout << "\nServer stopped.\n";
  base::CleanupSockets();
  return 0;
}
