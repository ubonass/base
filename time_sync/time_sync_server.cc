#include "time_sync_server.h"

#include <cstring>

#ifndef _WIN32
#include <netinet/in.h>
#endif

#include "absl/strings/string_view.h"

namespace base {

TimeSyncServer::TimeSyncServer(uint16_t port) : port_(port) {
  // Create a non-blocking UDP socket bound to all interfaces.
  auto socket_result =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kUdp,
                   /*blocking=*/false);
  CHECK(socket_result.ok()) << socket_result.status().message();
  socket_ = *socket_result;

  auto bind_status = Bind(socket_, SocketAddress(IpAddress::Any4(), port_));
  CHECK(bind_status.ok()) << bind_status.message();

  LOGI("Time sync server listening on port {}", port_);
}

TimeSyncServer::~TimeSyncServer() {
  if (socket_ != kInvalidSocketFd) {
    (void)Close(socket_);
  }
}

void TimeSyncServer::Run() {
  char buffer[sizeof(SyncMessage)];

  while (true) {
    // Wait up to 100 ms for an incoming packet.
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(socket_, &read_set);
    struct timeval tv{0, 100000};  // 100 ms

    int result =
        select(static_cast<int>(socket_ + 1), &read_set, nullptr, nullptr, &tv);
    if (result < 0) {
      LOGE("select failed");
      continue;
    }
    if (result == 0) {
      continue;  // timeout, loop again
    }

    // Receive with recvfrom so we can reply to the sender's address.
    struct sockaddr_in client_addr{};
    socklen_t client_addr_len = sizeof(client_addr);
    int recv_len = recvfrom(socket_, buffer, sizeof(buffer), 0,
                            reinterpret_cast<struct sockaddr*>(&client_addr),
                            &client_addr_len);
    if (recv_len < 0) {
      LOGE("recvfrom failed");
      continue;
    }

    int64_t t2 = CurrentTimeMicros();  // server receive timestamp

    SyncMessage req;
    std::memcpy(&req, buffer, sizeof(req));

    // Echo back with server-side timestamps filled in.
    SyncMessage resp;
    resp.sequence = req.sequence;
    resp.t1 = req.t1;
    resp.t2 = t2;
    resp.t3 = CurrentTimeMicros();  // server send timestamp

    SocketAddress dest(reinterpret_cast<const sockaddr*>(&client_addr),
                       client_addr_len);
    absl::string_view data(reinterpret_cast<const char*>(&resp), sizeof(resp));
    auto send_result = SendTo(socket_, dest, data);
    if (!send_result.ok()) {
      LOGE("SendTo failed: {}", send_result.status().message());
    }
  }
}

}  // namespace base

#if 0
// Standalone entry point for the time synchronization server.
int main() {
  if (!base::InitializeSockets()) {
    LOGE("Failed to initialize sockets");
    return 1;
  }

  base::TimeSyncServer server(base::kSyncPort);
  server.Run();

  base::CleanupSockets();
  return 0;
}
#endif
