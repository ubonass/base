#include "time_sync_client.h"

#include <cmath>

#ifdef _WIN32
// Suppress deprecation warning for gethostbyname on Windows.
// The modern replacement (getaddrinfo) requires more boilerplate;
// gethostbyname is sufficient for this synchronization utility.
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#endif

#include "absl/types/span.h"

namespace base {

TimeSyncClient::TimeSyncClient(const std::string& server_ip,
                               uint16_t port,
                               bool use_kalman)
    : server_ip_(server_ip), port_(port), use_kalman_(use_kalman) {
  // Resolve the server hostname to an IP address.
  struct hostent* server = gethostbyname(server_ip_.c_str());
  if (!server) {
    LOGE("Failed to resolve server address: {}", server_ip_);
    exit(EXIT_FAILURE);
  }
  in_addr addr;
  std::memcpy(&addr, server->h_addr, server->h_length);
  server_addr_ = SocketAddress(IpAddress(addr), port_);

  // Create a non-blocking UDP socket.
  auto socket_result =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kUdp,
                   /*blocking=*/false);
  CHECK(socket_result.ok()) << socket_result.status().message();
  socket_ = *socket_result;

  if (use_kalman_) {
    kalman_.Reset();
  }
}

TimeSyncClient::~TimeSyncClient() {
  Stop();
  if (socket_ != kInvalidSocketFd) {
    (void)Close(socket_);
  }
}

void TimeSyncClient::Start(int interval_ms, int probes_per_interval) {
  if (running_)
    return;
  running_ = true;
  sync_thread_ = PlatformThread::SpawnJoinable(
      [this, interval_ms, probes_per_interval]() mutable {
        SyncLoop(interval_ms, probes_per_interval);
      },
      "TimeSyncClient");
}

void TimeSyncClient::Stop() {
  if (running_) {
    running_ = false;
    sync_thread_.Finalize();
  }
}

// void TimeSyncClient::SetOnOffsetUpdated(std::function<void(int64_t)> cb) {
//   MutexLock lock(&callback_mutex_);
//   on_offset_updated_ = std::move(cb);
// }

int64_t TimeSyncClient::GetEstimatedServerTime() {
  return CurrentTimeMicros() + GetOffsetUs();
}

int64_t TimeSyncClient::GetOffsetUs() {
  if (use_kalman_) {
    MutexLock lock(&kalman_mutex_);
    kalman_.PredictTo(CurrentTimeMicros());
    return static_cast<int64_t>(std::round(kalman_.GetOffset()));
  } else {
    return offset_estimate_us_.load();
  }
}

void TimeSyncClient::SyncLoop(int interval_ms, int probes_per_interval) {
  uint32_t seq = 0;
  int64_t next_send = CurrentTimeMicros();

  while (running_) {
    int64_t now = CurrentTimeMicros();
    if (now >= next_send) {
      for (int i = 0; i < probes_per_interval; ++i)
        SendRequest(seq++);
      next_send = now + interval_ms * 1000;
    }

    // Poll the socket with a short timeout so we can check |running_| often.
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(socket_, &read_set);
    struct timeval tv{0, 10000};  // 10 ms

    int result =
        select(static_cast<int>(socket_ + 1), &read_set, nullptr, nullptr, &tv);
    if (result > 0 && FD_ISSET(socket_, &read_set)) {
      HandleResponse();
    }
  }
}

void TimeSyncClient::SendRequest(uint32_t seq) {
  SyncMessage req;
  req.sequence = seq;
  req.t1 = CurrentTimeMicros();
  req.t2 = 0;
  req.t3 = 0;

  absl::string_view data(reinterpret_cast<const char*>(&req), sizeof(req));
  auto result = SendTo(socket_, server_addr_, data);
  if (!result.ok()) {
    LOGW("SendTo failed: {}", result.status().message());
  }
}

void TimeSyncClient::HandleResponse() {
  char buffer[sizeof(SyncMessage)];
  auto recv_result = Receive(socket_, absl::Span<char>(buffer, sizeof(buffer)));
  if (!recv_result.ok()) {
    return;  // EAGAIN or transient error; will retry next loop iteration
  }
  if (recv_result->size() != sizeof(SyncMessage)) {
    return;  // unexpected packet size; discard
  }

  int64_t t4 = CurrentTimeMicros();  // client receive timestamp

  SyncMessage resp;
  std::memcpy(&resp, buffer, sizeof(resp));

  int64_t t1 = resp.t1;
  int64_t t2 = resp.t2;
  int64_t t3 = resp.t3;

  // Round-trip time = total elapsed - server processing time.
  int64_t rtt = (t4 - t1) - (t3 - t2);
  if (rtt < 0 || rtt > 50000) {
    return;  // discard samples with RTT > 50 ms (likely network anomaly)
  }

  // NTP clock offset formula.
  int64_t offset = ((t2 - t1) + (t3 - t4)) / 2;

  if (use_kalman_) {
    MutexLock lock(&kalman_mutex_);
    kalman_.PredictTo(t4);
    // Scale measurement noise variance proportionally to RTT squared.
    double R = static_cast<double>(rtt * rtt) / 4.0;
    kalman_.Update(static_cast<double>(offset), R);
    // Notify external listener with the updated offset estimate.
    int64_t estimated = static_cast<int64_t>(std::round(kalman_.GetOffset()));
    // Copy callback under lock, then invoke without holding the lock.
    if (on_offset_updated) {
      on_offset_updated(estimated);
    }
  } else {
    MutexLock lock(&filter_mutex_);
    recent_offsets_.push_back(offset);
    if (recent_offsets_.size() > 10) {
      recent_offsets_.pop_front();
    }
    int64_t sum = 0;
    for (int64_t v : recent_offsets_) {
      sum += v;
    }
    offset_estimate_us_ = sum / static_cast<int64_t>(recent_offsets_.size());
    // Notify external listener with the updated moving-average estimate.
    int64_t estimated = offset_estimate_us_.load();
    if (on_offset_updated) {
      on_offset_updated(estimated);
    }
  }
}

}  // namespace base

#if 0
// Standalone smoke-test entry point.
// Usage: time_sync_client <server_ip> [use_kalman]
//   use_kalman: 0 = moving average, 1 = Kalman filter (default)
int main(int argc, char* argv[]) {
  if (argc < 2) {
    LOGE("Usage: {} <server_ip> [use_kalman]", argv[0]);
    return 1;
  }

  std::string server_ip = argv[1];
  bool use_kalman = true;
  if (argc >= 3) {
    use_kalman = (std::stoi(argv[2]) != 0);
  }

  if (!base::InitializeSockets()) {
    LOGE("Failed to initialize sockets");
    return 1;
  }

  base::TimeSyncClient client(server_ip, base::kSyncPort, use_kalman);
  client.Start(100);

  LOGI("Synchronizing with {} ... (Ctrl+C to stop)",
       use_kalman ? "Kalman filter" : "moving average");

  for (int i = 0; i < 600; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    int64_t est = client.GetEstimatedServerTime();
    int64_t local = base::CurrentTimeMicros();
    LOGI("local={} est_server={} diff={} us", local, est, est - local);
  }

  client.Stop();
  base::CleanupSockets();
  return 0;
}
#endif
