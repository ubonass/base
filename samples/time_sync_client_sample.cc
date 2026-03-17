// time_sync_client_sample.cc
//
// Demonstrates how to use base::TimeSyncClient to synchronize a local
// monotonic clock against a remote TimeSyncServer.
//
// Two filter strategies are exercised side by side:
//   * Kalman filter  -- tracks clock offset AND drift rate jointly; more
//                       accurate for long sessions and drifting oscillators.
//   * Moving average -- simple 10-sample average; lower overhead, suitable
//                       for short-lived or highly stable connections.
//
// Usage
// -----
//   time_sync_client_sample [server_ip] [port] [duration_secs]
//
//     server_ip     IP address or hostname of the TimeSyncServer
//                   (default: 127.0.0.1)
//     port          UDP port the server is listening on (default: 9876)
//     duration_secs How many seconds to run (default: 30)
//
// Architecture
// ------------
//   main()
//     +-- TimeSyncClient (Kalman)   <- background thread via PlatformThread
//     +-- TimeSyncClient (MovAvg)   <- background thread via PlatformThread
//
//   main loop: sleep 1 s, then query both clients and print a comparison row.

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>

#include "logging.h"
#include "time_sync/time_sync_client.h"
#include "time_sync/time_sync_common.h"
#include "time_utils.h"

// --------------------------------------------------------------------
//  Formatting helpers
// --------------------------------------------------------------------

namespace {

void PrintBanner(const std::string& server_ip, uint16_t port, int duration_s) {
  std::cout << "+----------------------------------------------+\n"
            << "|      Time Sync Client  --  base library      |\n"
            << "+----------------------------------------------+\n"
            << "\n"
            << "  Server   : " << server_ip << ":" << port << "\n"
            << "  Duration : " << duration_s << " s\n"
            << "  Interval : 100 ms (probe rate)\n"
            << "\n";
}

void PrintTableHeader() {
  std::cout << std::left
            << std::setw(6)  << "t(s)"
            << std::setw(18) << "  Kalman offset"
            << std::setw(18) << "  MovAvg offset"
            << std::setw(18) << "  Local time (us)"
            << "\n"
            << std::string(60, '-') << "\n";
}

// Format a signed offset in microseconds with a descriptive suffix.
std::string FormatOffset(int64_t offset_us) {
  if (offset_us == 0)
    return "    0 us";

  char buf[32];
  if (std::abs(offset_us) < 1000) {
    std::snprintf(buf, sizeof(buf), "%+6lld us",
                  static_cast<long long>(offset_us));
  } else {
    double ms = offset_us / 1000.0;
    std::snprintf(buf, sizeof(buf), "%+6.2f ms", ms);
  }
  return buf;
}

void PrintTableRow(int elapsed_s,
                   int64_t kalman_offset_us,
                   int64_t movavg_offset_us,
                   int64_t local_us) {
  std::cout << std::left
            << std::setw(6)  << elapsed_s
            << "  " << std::setw(16) << FormatOffset(kalman_offset_us)
            << "  " << std::setw(16) << FormatOffset(movavg_offset_us)
            << "  " << local_us
            << "\n";
}

void PrintSummary(int64_t final_kalman_us, int64_t final_movavg_us) {
  std::cout << "\n"
            << std::string(60, '=') << "\n"
            << "  Final estimated offsets:\n"
            << "    Kalman filter  : " << FormatOffset(final_kalman_us) << "\n"
            << "    Moving average : " << FormatOffset(final_movavg_us) << "\n"
            << std::string(60, '=') << "\n";
}

}  // namespace

// --------------------------------------------------------------------
//  main
// --------------------------------------------------------------------

int main(int argc, char* argv[]) {
  // Parse arguments.
  std::string server_ip = "127.0.0.1";
  uint16_t port = base::kSyncPort;
  int duration_s = 30;

  if (argc >= 2)
    server_ip = argv[1];
  if (argc >= 3) {
    int p = std::stoi(argv[2]);
    if (p < 1 || p > 65535) {
      std::cerr << "Invalid port: " << argv[2] << "\n";
      return 1;
    }
    port = static_cast<uint16_t>(p);
  }
  if (argc >= 4)
    duration_s = std::stoi(argv[3]);

  if (!base::InitializeSockets()) {
    LOGE("Failed to initialize sockets");
    return 1;
  }

  PrintBanner(server_ip, port, duration_s);

  // Demo 1: Kalman filter
  // Tracks both offset and drift rate jointly. Preferred for long sessions.
  // Sends 3 probe packets per 100 ms interval for faster convergence.
  std::cout << "Starting Kalman-filter client ...\n";
  base::TimeSyncClient kalman_client(server_ip, port, /*use_kalman=*/true);
  kalman_client.Start(/*interval_ms=*/100, /*probes_per_interval=*/3);

  // Demo 2: Moving-average filter
  // Simple 10-sample mean. Lower CPU cost; less accurate under drift.
  // Sends 1 probe packet per 100 ms interval (default).
  std::cout << "Starting moving-average client ...\n\n";
  base::TimeSyncClient movavg_client(server_ip, port, /*use_kalman=*/false);
  movavg_client.Start(/*interval_ms=*/100, /*probes_per_interval=*/1);

  // Give both clients a couple of probe round-trips before sampling.
  std::this_thread::sleep_for(std::chrono::milliseconds(500));

  PrintTableHeader();

  int64_t final_kalman_offset = 0;
  int64_t final_movavg_offset = 0;

  for (int elapsed = 1; elapsed <= duration_s; ++elapsed) {
    std::this_thread::sleep_for(std::chrono::seconds(1));

    int64_t local_us = base::CurrentTimeMicros();

    // GetEstimatedServerTime() returns the best-guess server time (us).
    // Subtracting the local clock yields the estimated offset.
    int64_t kalman_offset = kalman_client.GetEstimatedServerTime() - local_us;
    int64_t movavg_offset = movavg_client.GetEstimatedServerTime() - local_us;

    PrintTableRow(elapsed, kalman_offset, movavg_offset, local_us);

    final_kalman_offset = kalman_offset;
    final_movavg_offset = movavg_offset;
  }

  kalman_client.Stop();
  movavg_client.Stop();

  PrintSummary(final_kalman_offset, final_movavg_offset);

  base::CleanupSockets();
  return 0;
}

// Typical usage (two terminals):
//   Terminal 1: time_sync_server_sample
//   Terminal 2: 
// +----------------------------------------------+
// |      Time Sync Client  --  base library      |
// +----------------------------------------------+

//   Server   : 127.0.0.1:9876
//   Duration : 30 s
//   Interval : 100 ms (probe rate)

// Starting Kalman-filter client ...
// Starting moving-average client ...

// t(s)    Kalman offset     MovAvg offset     Local time (us)
// ------------------------------------------------------------
// 1          +20 us          +1.99 ms         154905715232
// 2          +24 us            +40 us         154906723733
// 3          +28 us            +62 us         154907734348
// 4          +27 us            +55 us         154908741496
// 5          +30 us            +68 us         154909749575
// 6          +33 us            +89 us         154910758907
// 7          +34 us            +49 us         154911767863
// 8          +34 us            +60 us         154912780716
// 9          +32 us            +47 us         154913785790
// 10         +35 us            +42 us         154914796086
// 11         +35 us            +43 us         154915815670
// 12         +35 us            +79 us         154916824208
// 13         +36 us            +72 us         154917831905
// 14         +36 us            +55 us         154918839219
// 15         +35 us            +50 us         154919857258
// 16         +36 us            +57 us         154920867271
// 17         +39 us            +82 us         154921876018
// 18         +41 us           +150 us         154922891069
// 19         +39 us            +73 us         154923901416
// 20         +38 us            +84 us         154924911522
// 21         +35 us            +27 us         154925924424
// 22         +37 us            +48 us         154926932111
// 23         +36 us            +76 us         154927948458
// 24         +34 us            +58 us         154928972016
// 25         +35 us            +66 us         154929981499
// 26         +34 us            +54 us         154930987924
// 27         +35 us            +52 us         154931999674
// 28         +36 us            +55 us         154933007980
// 29         +37 us            +63 us         154934018429
// 30         +35 us            +68 us         154935035018

// ============================================================
//   Final estimated offsets:
//     Kalman filter  :    +35 us
//     Moving average :    +68 us
// ============================================================
