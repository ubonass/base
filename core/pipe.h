#ifndef CORE_PIPE_H
#define CORE_PIPE_H

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

// clang-format off
#include "base/macros.h"
// clang-format on

// event.h pulls in <windows.h> on Windows (required for HANDLE).
#include "base/event.h"
#include "base/mutex.h"
#include "base/platform_thread.h"

namespace core {

// Windows named pipe with overlapped (async) I/O.
//
// All blocking operations (WaitForClient, WriteBytes, ReadBytes) release the
// internal lock while waiting so Close() can cancel them from another thread.
// Concurrent calls to the same I/O method are not supported.
class Pipe {
 public:
  // Type of data flow as seen from the server side.
  enum class Type : uint8_t {
    kInbound,   // Server reads only  (client writes).
    kOutbound,  // Server writes only (client reads).
    kDuplex,    // Both sides read and write.
  };

  // Lifecycle state of the pipe handle.
  enum class State : uint8_t {
    kNone,        // No handle opened yet
    kListening,   // Waiting for client
    kConnected,   // Connected and idle
    kReading,     // Read in progress
    kWriting,     // Write in progress
    kPeerClosed,  // Remote side closed
    kClosed       // Closed locally
  };

  using NotifyClose = std::function<void(uint32_t instance_id)>;

  // `base_name` is the logical pipe name (e.g. "MyApp"); the full UNC path
  // \\.\pipe\<base_name> is built internally.
  explicit Pipe(uint32_t instance_id, std::string_view base_name, Type type);
  Pipe(const Pipe&) = delete;
  Pipe& operator=(const Pipe&) = delete;
  ~Pipe();

  NotifyClose notify_close = nullptr;

  // Create a server-side pipe and block until a client connects or Close() is
  // called. Returns false if the pipe could not be created, if the wait was
  // cancelled by Close(), or if an unexpected I/O error occurred.
  NODISCARD bool WaitForClient();

  // Connect as a client to an existing server-side pipe. Returns false
  // immediately if no server is listening. Set `server_expected` to false to
  // suppress the error log when the server may not yet be running.
  NODISCARD bool Connect(bool server_expected = true);

  // Cancel any pending I/O and close the pipe handle.
  // Safe to call from a different thread while WaitForClient is blocking.
  void Close();

  NODISCARD State GetState() const noexcept { return state_; }

  // True when a write or read can be issued.
  NODISCARD bool IsConnected() const noexcept {
    return state_ == State::kConnected || state_ == State::kWriting ||
           state_ == State::kReading;
  }

  // Typed write: serialises a trivially-copyable value into the pipe.
  template <typename T>
  NODISCARD bool Write(const T& value) {
    static_assert(std::is_trivially_copyable<T>::value,
                  "Pipe::Write<T> requires a trivially-copyable type");
    return WriteBytes(&value, sizeof(T));
  }

  // Raw write: sends exactly `size` bytes from `data`.
  NODISCARD bool WriteBytes(const void* data, size_t size);

  // Typed read: deserialises a trivially-copyable value from the pipe.
  // `timeout_ms` of 0 means wait indefinitely.
  template <typename T>
  NODISCARD bool Read(T* out, int timeout_ms = 0) {
    static_assert(std::is_trivially_copyable<T>::value,
                  "Pipe::Read<T> requires a trivially-copyable type");
    return ReadBytes(out, sizeof(T), timeout_ms);
  }

  // Raw read: receives exactly `size` bytes into `buffer`.
  // Blocks for at most `timeout_ms` milliseconds (0 = indefinite).
  NODISCARD bool ReadBytes(void* buffer, size_t size, int timeout_ms = 0);

  // Returns the base name passed to the constructor (e.g. "MyApp").
  std::string_view Name() const noexcept { return base_name_; }

 private:
  // True when a (re)connection attempt is valid for the current state.
  bool CanConnect() const noexcept {
    return state_ == State::kNone || state_ == State::kPeerClosed ||
           state_ == State::kClosed;
  }

  // Close the pipe handle and set state to kPeerClosed.
  // Must be called while lock_ is held.
  void MarkDisconnected();

  // Await overlapped I/O completion and validate the transfer count.
  // Releases lock_ while waiting; must be called with lock_ held.
  // Sets state_ to kConnected on success, kPeerClosed on I/O error.
  NODISCARD bool FinishOverlapped(bool pending,
                                  HANDLE event,
                                  OVERLAPPED& ov,
                                  DWORD expected_bytes,
                                  int timeout_ms,
                                  std::string_view op);

  // Allocate a server-side named pipe handle (CreateNamedPipeW).
  NODISCARD HANDLE CreateNamedPipeHandle() const;

  // Open the client end of an existing named pipe (CreateFileW).
  NODISCARD HANDLE OpenNamedPipeHandle() const;

  // ---- Identity -----------------------------------------------------------
  uint32_t instance_id_;
  const std::string base_name_;   // Logical name, e.g. "MyApp".
  const std::wstring pipe_path_;  // Full UNC path: \\.\pipe\<base_name>.
  const Type type_;

  // ---- Pipe handle --------------------------------------------------------
  HANDLE handle_ = INVALID_HANDLE_VALUE;

  // ---- Overlapped I/O completion events (auto-reset, initially unsignaled) -
  // Created once in the constructor and reused across Write/Read calls.
  HANDLE write_event_ = nullptr;
  HANDLE read_event_ = nullptr;

  // ---- Synchronisation ----------------------------------------------------
  mutable base::Mutex lock_;
  State state_ = State::kNone;
};

// Named-pipe server that accepts multiple clients sequentially.
//
// Each connected client is dispatched to a short-lived detached thread via the
// ClientHandler callback. Start() launches a background accept loop; Stop()
// cancels it and waits for the loop thread to exit.
class PipeServer {
 public:
  // Invoked on a detached thread for every accepted client connection.
  // `instance_id` is a monotonically-increasing connection counter (from 1).
  using ClientHandler = std::function<void(Pipe&, uint32_t instance_id)>;

  PipeServer() = default;
  PipeServer(const PipeServer&) = delete;
  PipeServer& operator=(const PipeServer&) = delete;
  ~PipeServer();

  // Launches the accept loop. Returns false if already running or arguments
  // are invalid.
  NODISCARD bool Start(std::string_view base_name,
                       Pipe::Type type,
                       ClientHandler handler);

  // Stops the accept loop, closes all active pipes, and waits for the server
  // thread to exit. Returns false if not running.
  NODISCARD bool Stop();

  NODISCARD bool IsRunning() const { return is_running_; }

 private:
  void ServerThread();

  base::Mutex start_mutex_;
  std::string base_name_;
  Pipe::Type type_ = Pipe::Type::kDuplex;
  ClientHandler handler_;

  // PipeRegistry is reference-counted so that notify_close lambdas captured by
  // detached Pipe instances can safely outlive PipeServer itself.
  struct PipeRegistry {
    base::Mutex mutex;
    // Keyed by instance_id. Entries are removed immediately when the Pipe is
    // destroyed (via notify_close), so no periodic pruning is needed.
    std::map<uint32_t, std::weak_ptr<Pipe>> pipes;
  };
  std::shared_ptr<PipeRegistry> registry_ = std::make_shared<PipeRegistry>();

  base::PlatformThread server_thread_;

  // Monotonically-increasing counter for assigning instance IDs to connections.
  // Member (not static) so each PipeServer instance has its own sequence.
  std::atomic<uint32_t> instance_id_counter_{0};

  std::atomic<bool> is_running_{false};
};

// Auto-reconnecting named-pipe client.
//
// Connects to the server pipe, invokes the handler, then loops.
// The handler returns true to reconnect or false to stop.
class PipeClient {
 public:
  // Called when the pipe is connected. Returns true to reconnect after the
  // call returns, false to exit the client loop.
  using Handler = std::function<bool(Pipe&)>;

  PipeClient() = default;
  PipeClient(const PipeClient&) = delete;
  PipeClient& operator=(const PipeClient&) = delete;
  ~PipeClient();

  // Launches the client loop. Retries Connect() with a 100 ms back-off until
  // the server is available, then invokes the handler. Repeats if the handler
  // returns true. Returns false if already running or arguments are invalid.
  NODISCARD bool Start(std::string_view base_name,
                       Pipe::Type type,
                       Handler handler);

  // Signals the client loop to stop, closes any in-progress pipe, and waits
  // for the client thread to exit. Returns false if not running.
  NODISCARD bool Stop();

  NODISCARD bool IsRunning() const { return is_running_; }

 private:
  void ClientThread();

  base::Mutex start_mutex_;
  std::string base_name_;
  Pipe::Type type_ = Pipe::Type::kDuplex;
  Handler handler_;

  std::optional<Pipe> pipe_;
  base::PlatformThread client_thread_;

  std::atomic<bool> is_running_{false};
};

}  // namespace core

#endif  // CORE_PIPE_H
