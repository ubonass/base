#ifndef TIME_SYNC_SERVER_H
#define TIME_SYNC_SERVER_H

#include "socket.h"
#include "time_sync_common.h"

namespace base {

// UDP-based time synchronization server.
//
// Listens for SyncMessage probe packets from TimeSyncClient instances and
// immediately echoes each packet back with server-side receive (t2) and
// send (t3) timestamps filled in.  The client uses these four timestamps
// to compute and filter the clock offset.
class TimeSyncServer {
 public:
  explicit TimeSyncServer(uint16_t port);
  ~TimeSyncServer();

  // Runs the server event loop. Blocks indefinitely; call from a dedicated
  // thread or process.
  void Run();

 private:
  uint16_t port_;
  SocketFd socket_ = kInvalidSocketFd;
};

}  // namespace base

#endif  // TIME_SYNC_SERVER_H
