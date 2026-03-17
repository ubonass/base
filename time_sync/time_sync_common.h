#ifndef TIME_SYNC_COMMON_H
#define TIME_SYNC_COMMON_H

#include <cstdint>
#include <cstring>

// base library: socket, logging, checks, time, and synchronization
#include "checks.h"
#include "logging.h"
#include "mutex.h"
#include "socket.h"
#include "time_utils.h"

namespace base {

// Platform-specific socket initialization. Must be called once before any
// socket operation. On POSIX this is a no-op; on Windows it calls WSAStartup.
inline bool InitializeSockets() {
#ifdef _WIN32
  WSADATA wsa_data;
  return WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0;
#else
  return true;
#endif
}

// Cleanup counterpart for InitializeSockets(). Call once at program exit.
inline void CleanupSockets() {
#ifdef _WIN32
  WSACleanup();
#endif
}

// Wire-format sync message exchanged between client and server.
// Packed to avoid padding between fields.
#pragma pack(push, 1)
struct SyncMessage {
  uint32_t sequence;  // monotonically increasing sequence number
  int64_t t1;         // client send timestamp (microseconds, monotonic)
  int64_t t2;         // server receive timestamp (microseconds, monotonic)
  int64_t t3;         // server send timestamp (microseconds, monotonic)
                      // t4 (client receive) is recorded locally, not in packet
};
#pragma pack(pop)

// Default UDP port used for time synchronization.
constexpr uint16_t kSyncPort = 9876;

// Two-state Kalman filter that jointly estimates clock offset (us) and
// drift rate (ppm) between a client and a server.
class KalmanFilter {
 public:
  KalmanFilter();

  // Reset all state to initial values.
  void Reset();

  // Advance the filter state to |now_us| using the process model.
  void PredictTo(int64_t now_us);

  // Incorporate a new offset measurement. |R| is the measurement noise
  // variance (us^2), typically derived from the round-trip time.
  void Update(double meas_offset_us, double R);

  // Returns the current best-estimate clock offset in microseconds.
  double GetOffset() const;

  // Returns the current best-estimate clock drift in ppm.
  double GetDrift() const;

 private:
  // Run the predict step for a time delta of |dt| seconds.
  void Predict(double dt);

  double x_[2];     // state vector: [offset (us), drift (ppm)]
  double P_[2][2];  // error covariance matrix
  double Q_[2][2];  // process noise covariance matrix
  int64_t last_update_us_;
};

}  // namespace base

#endif  // TIME_SYNC_COMMON_H
