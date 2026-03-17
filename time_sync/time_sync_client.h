#ifndef TIME_SYNC_CLIENT_H
#define TIME_SYNC_CLIENT_H

#include <atomic>
#include <deque>
#include <functional>
#include <string>

#include "mutex.h"
#include "platform_thread.h"
#include "socket_address.h"
#include "time_sync_common.h"

namespace base {

// UDP-based time synchronization client.
//
// Periodically sends NTP-style probe packets to a TimeSyncServer and uses the
// four-timestamp exchange to estimate the local-to-server clock offset.  Two
// filtering strategies are supported:
//   - Kalman filter (default): tracks offset and drift jointly; preferred for
//     long-running sessions where the oscillator may drift.
//   - Moving average: simpler, suitable for stable, short-lived connections.
class TimeSyncClient {
 public:
  // Constructs the client but does not begin synchronization.
  // |use_kalman| selects between Kalman filter (true) and moving average.
  TimeSyncClient(const std::string& server_ip,
                 uint16_t port,
                 bool use_kalman = true);
  ~TimeSyncClient();

  // Starts the background synchronization thread.
  // |interval_ms| controls how often a burst of probe packets is sent (default
  // 100 ms). |probes_per_interval| controls how many probe packets are sent per
  // burst (default 5).
  void Start(int interval_ms = 100, int probes_per_interval = 5);

  // Signals the sync thread to stop and blocks until it exits.
  void Stop();

  // Returns the estimated server time in microseconds (monotonic clock).
  // Thread-safe; may be called from any thread after Start().
  int64_t GetEstimatedServerTime();

  // Returns the current estimated clock offset (server - local) in microseconds.
  // A positive value means the server clock is ahead of the local clock.
  // Thread-safe; may be called from any thread after Start().
  int64_t GetOffsetUs();

  // Install a callback that will be invoked after each completed probe with
  // the current offset estimate (in microseconds). The callback will be
  // invoked from the internal sync thread; callers should ensure the
  // callback is thread-safe. Passing an empty function clears the callback.
  // void SetOnOffsetUpdated(std::function<void(int64_t)> cb);

  using OffsetUpdatedCallback = std::function<void(int64_t)>;
  OffsetUpdatedCallback on_offset_updated;

 private:
  void SyncLoop(int interval_ms, int probes_per_interval);
  void SendRequest(uint32_t seq);
  void HandleResponse();

  std::string server_ip_;
  uint16_t port_;
  SocketFd socket_ = kInvalidSocketFd;
  SocketAddress server_addr_;

  std::atomic<bool> running_{false};
  PlatformThread sync_thread_;

  const bool use_kalman_;

  // Kalman filter state (protected by kalman_mutex_).
  KalmanFilter kalman_;
  Mutex kalman_mutex_;

  // Moving-average state (protected by filter_mutex_).
  Mutex filter_mutex_;
  std::deque<int64_t> recent_offsets_;
  std::atomic<int64_t> offset_estimate_us_{0};
};

}  // namespace base

#endif  // TIME_SYNC_CLIENT_H
