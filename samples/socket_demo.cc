// socket_demo.cc
//
// Demonstrates how to combine Executor (background I/O thread) with the
// EventLoop socket-registration API for asynchronous TCP communication.
//
// Architecture
// ---------------------------------------------------------------------
//  TcpEchoServer
//    * Owns a dedicated Executor ("EchoServer").
//    * Registers a non-blocking listening socket with the EventLoop so that
//      accept(), recv() and error handling are all event-driven callbacks
//      (SocketEventListener::OnSocketEvent).
//    * Echoes every byte it receives back to the sender.
//
//  TcpClient
//    * Owns a dedicated Executor ("Client-N").
//    * Uses a blocking connect() (simple and cross-platform) then switches to
//      non-blocking I/O and registers the connected socket with its own
//      EventLoop for event-driven receive.
//    * Posts the connect+send work as tasks so the work runs on the
//      Executor's background thread.
//
// Three demos are run from main():
//   Demo1 - Single client sends multiple short messages; server echoes them.
//   Demo2 - Client sends a large 32 KB payload; server echoes it back.
//   Demo3 - Three independent clients connect and send concurrently.
// ---------------------------------------------------------------------

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "async.h"
#include "event.h"
#include "io/executor.h"
#include "logging.h"
#include "socket.h"
#include "socket_address.h"
#include "units/time_delta.h"

// ============================================================
//  Helpers
// ============================================================

namespace {

void PrintSection(const char* title) {
  std::cout << "\n══════════════════════════════════════════════\n"
            << "  " << title << "\n"
            << "══════════════════════════════════════════════\n";
}

// Fully send `data` over a blocking or non-blocking socket, retrying until
// every byte is sent or an unrecoverable error occurs.
bool SendAll(base::SocketFd fd, absl::string_view data) {
  while (!data.empty()) {
    auto result = base::Send(fd, data);
    if (!result.ok()) {
      if (result.status().code() == absl::StatusCode::kUnavailable) {
        // Would-block on non-blocking socket: spin (demo only, not production).
        continue;
      }
      std::cerr << "Send error: " << result.status() << "\n";
      return false;
    }
    data = *result;  // unsent remainder
  }
  return true;
}

// ============================================================
//  TcpEchoServer
//
//  Event-driven TCP echo server that lives entirely on its own Executor.
//  All socket operations happen on the executor thread; the EventLoop
//  drives them via SocketEventListener callbacks.
// ============================================================

class TcpEchoServer : public base::SocketEventListener {
 public:
  // `port` – TCP port to listen on; pass 0 to let the OS pick a free port.
  // `expected_clients` – how many clients will connect before done_.Set()
  //                      is called.
  explicit TcpEchoServer(uint16_t port, int expected_clients = 1)
      : executor_("EchoServer", base::ThreadPriority::kNormal),
        port_(port),
        expected_clients_(expected_clients) {}

  ~TcpEchoServer() {
    // Run cleanup on the executor thread before the executor destructs.
    base::sync_call(executor_, [this] { Cleanup(); });
  }

  // Starts listening. Blocks until the socket is ready.
  // Returns false on failure.
  bool Start() {
    return base::sync_call(executor_, [this]() -> bool {
      // Create and configure the listening socket.
      auto fd_or = base::CreateSocket(base::IpAddressFamily::IP_V4,
                                      base::SocketProtocol::kTcp,
                                      /*blocking=*/false);
      if (!fd_or.ok()) {
        std::cerr << "[server] CreateSocket: " << fd_or.status() << "\n";
        return false;
      }
      listen_fd_ = *fd_or;

      // Bind to any local address on the requested port (0 → OS picks).
      base::SocketAddress addr(base::IpAddress::Any4(), port_);
      if (auto s = base::Bind(listen_fd_, addr); !s.ok()) {
        std::cerr << "[server] Bind: " << s << "\n";
        base::Close(listen_fd_);
        listen_fd_ = base::kInvalidSocketFd;
        return false;
      }
      if (auto s = base::Listen(listen_fd_, 32); !s.ok()) {
        std::cerr << "[server] Listen: " << s << "\n";
        base::Close(listen_fd_);
        listen_fd_ = base::kInvalidSocketFd;
        return false;
      }

      // Discover the actual port (needed when port_ was 0).
      auto addr_or = base::GetSocketAddress(listen_fd_);
      if (addr_or.ok())
        port_ = addr_or->port();

      // Register with the event loop; callbacks arrive on this thread.
      executor_.event_loop().RegisterSocket(listen_fd_,
                                            base::kSocketEventReadable, this);

      std::cout << "[server] listening on port " << port_ << "\n";
      return true;
    });
  }

  // Blocks until `expected_clients` clients have fully disconnected.
  bool WaitDone(base::TimeDelta timeout) { return done_.Wait(timeout); }

  uint16_t port() const { return port_; }
  size_t bytes_echoed() const {
    return bytes_echoed_.load(std::memory_order_relaxed);
  }

 private:
  // ---- SocketEventListener ----

  // Called on the executor (EventLoop) thread.
  void OnSocketEvent(base::EventLoop* loop,
                     base::SocketFd fd,
                     base::SocketEventMask events) override {
    if (fd == listen_fd_) {
      HandleAccept(loop);
    } else {
      HandleClientData(loop, fd, events);
    }
  }

  // ---- Internal helpers (all run on executor thread) ----

  void HandleAccept(base::EventLoop* loop) {
    auto result = base::Accept(listen_fd_, /*blocking=*/false);
    if (!result.ok()) {
      if (result.status().code() != absl::StatusCode::kUnavailable) {
        std::cerr << "[server] Accept error: " << result.status() << "\n";
      }
      // Re-arm for next accept (level-triggered EventLoopWin).
      if (!loop->SupportsEdgeTriggered()) {
        loop->RearmSocket(listen_fd_, base::kSocketEventReadable);
      }
      return;
    }

    base::SocketFd cfd = result->fd;
    std::cout << "[server] accepted connection from " << result->peer_address
              << "  (fd=" << cfd << ")\n";

    loop->RegisterSocket(
        cfd, base::kSocketEventReadable | base::kSocketEventError, this);
    client_fds_.push_back(cfd);

    // Re-arm the listen socket for the next client.
    if (!loop->SupportsEdgeTriggered()) {
      loop->RearmSocket(listen_fd_, base::kSocketEventReadable);
    }
  }

  void HandleClientData(base::EventLoop* loop,
                        base::SocketFd fd,
                        base::SocketEventMask events) {
    if (events & base::kSocketEventReadable) {
      char buf[8192];
      auto span_or = base::Receive(fd, absl::MakeSpan(buf));
      if (span_or.ok() && !span_or->empty()) {
        absl::string_view data(span_or->data(), span_or->size());

        // Print first 60 chars so large payloads don't flood stdout.
        auto preview = data.substr(0, std::min<size_t>(data.size(), 60));
        std::cout << "[server] recv " << data.size() << " bytes from fd=" << fd
                  << "  \"" << std::string(preview.data(), preview.size())
                  << (data.size() > 60 ? "..." : "") << "\"\n";

        // Echo the data back to the same client.
        SendAll(fd, data);
        bytes_echoed_.fetch_add(data.size(), std::memory_order_relaxed);

        // Re-arm for next read (level-triggered).
        if (!loop->SupportsEdgeTriggered()) {
          loop->RearmSocket(fd, base::kSocketEventReadable);
        }
      } else {
        // Readable with 0 bytes → clean EOF; or error on the Receive.
        CloseClient(loop, fd);
      }
    }

    if (events & base::kSocketEventError) {
      CloseClient(loop, fd);
    }
  }

  void CloseClient(base::EventLoop* loop, base::SocketFd fd) {
    auto it = std::find(client_fds_.begin(), client_fds_.end(), fd);
    if (it == client_fds_.end()) {
      return;  // Already closed (e.g. both EOF and error flags set on same
               // event).
    }
    std::cout << "[server] client fd=" << fd << " disconnected\n";
    loop->UnregisterSocket(fd);
    base::Close(fd);
    client_fds_.erase(it);

    if (++clients_done_ >= expected_clients_) {
      done_.Set();
    }
  }

  void Cleanup() {
    auto& loop = executor_.event_loop();
    for (base::SocketFd fd : client_fds_) {
      loop.UnregisterSocket(fd);
      base::Close(fd);
    }
    client_fds_.clear();
    if (listen_fd_ != base::kInvalidSocketFd) {
      loop.UnregisterSocket(listen_fd_);
      base::Close(listen_fd_);
      listen_fd_ = base::kInvalidSocketFd;
    }
  }

  base::Executor executor_;
  uint16_t port_;
  const int expected_clients_;

  base::SocketFd listen_fd_ = base::kInvalidSocketFd;
  std::vector<base::SocketFd> client_fds_;

  base::Event done_;
  std::atomic<int> clients_done_{0};
  std::atomic<size_t> bytes_echoed_{0};
};

// ============================================================
//  TcpClient
//
//  Async TCP client that runs on its own Executor.
//  • connect() is synchronous/blocking (simple and reliable on all platforms).
//  • After connecting, the socket is switched to non-blocking and registered
//    with the EventLoop for event-driven receive.
//  • All socket work runs on the Executor background thread.
// ============================================================

class TcpClient : public base::SocketEventListener {
 public:
  TcpClient(std::string name, base::SocketAddress server_addr)
      : name_(std::move(name)),
        server_addr_(server_addr),
        executor_(name_, base::ThreadPriority::kNormal) {}

  ~TcpClient() {
    base::sync_call(executor_, [this] {
      if (fd_ != base::kInvalidSocketFd) {
        executor_.event_loop().UnregisterSocket(fd_);
        base::Close(fd_);
        fd_ = base::kInvalidSocketFd;
      }
    });
  }

  // Synchronously connects to the server (blocks until connected or failed),
  // then fire-and-forgets the message sends via async_call.
  // Returns false if the connection could not be established.
  bool ConnectAndSend(std::vector<std::string> messages) {
    messages_ = std::move(messages);
    expected_echoes_ = static_cast<int>(messages_.size());

    // Block the caller until the socket is connected and registered with the
    // EventLoop.  sync_call propagates exceptions and returns the bool result.
    const bool ok = base::sync_call(executor_, [this]() -> bool {
      // Create a blocking socket for the easy synchronous connect.
      auto fd_or = base::CreateSocket(base::IpAddressFamily::IP_V4,
                                      base::SocketProtocol::kTcp,
                                      /*blocking=*/true);
      if (!fd_or.ok()) {
        std::cerr << "[" << name_ << "] CreateSocket: " << fd_or.status()
                  << "\n";
        return false;
      }
      fd_ = *fd_or;

      // Blocking connect.
      if (auto s = base::Connect(fd_, server_addr_); !s.ok()) {
        std::cerr << "[" << name_ << "] Connect: " << s << "\n";
        base::Close(fd_);
        fd_ = base::kInvalidSocketFd;
        return false;
      }
      std::cout << "[" << name_ << "] connected to " << server_addr_ << "\n";

      // Switch to non-blocking so the EventLoop can drive receives.
      base::SetSocketBlocking(fd_, false);

      // Register for readable events (echo back from server).
      executor_.event_loop().RegisterSocket(
          fd_, base::kSocketEventReadable | base::kSocketEventError, this);

      return true;
    });

    if (!ok)
      return false;

    // Fire-and-forget: send all messages on the executor thread.  The caller
    // does not need to wait — WaitDone() tracks completion via done_.
    base::async_call(executor_, [this] {
      for (size_t i = 0; i < messages_.size(); ++i) {
        const std::string& msg = messages_[i];
        std::cout << "[" << name_ << "] send[" << i << "] " << msg.size()
                  << " bytes: \""
                  << msg.substr(0, std::min<size_t>(msg.size(), 60))
                  << (msg.size() > 60 ? "..." : "") << "\"\n";
        if (!SendAll(fd_, msg))
          break;
      }
    });

    return true;
  }

  // Blocks until all echoes have been received (or timeout).
  bool WaitDone(base::TimeDelta timeout) { return done_.Wait(timeout); }

  size_t bytes_received() const {
    return bytes_received_.load(std::memory_order_relaxed);
  }

 private:
  // Called on the executor thread by the EventLoop.
  void OnSocketEvent(base::EventLoop* loop,
                     base::SocketFd fd,
                     base::SocketEventMask events) override {
    if (events & base::kSocketEventReadable) {
      char buf[8192];
      auto span_or = base::Receive(fd, absl::MakeSpan(buf));
      if (span_or.ok() && !span_or->empty()) {
        absl::string_view data(span_or->data(), span_or->size());
        bytes_received_.fetch_add(data.size(), std::memory_order_relaxed);

        auto preview = data.substr(0, std::min<size_t>(data.size(), 60));
        std::cout << "[" << name_ << "] echo recv " << data.size()
                  << " bytes: \"" << std::string(preview.data(), preview.size())
                  << (data.size() > 60 ? "..." : "") << "\"\n";

        ++echoes_received_;
        if (echoes_received_ >= expected_echoes_) {
          loop->UnregisterSocket(fd);
          base::Close(fd);
          fd_ = base::kInvalidSocketFd;
          std::cout << "[" << name_ << "] all echoes received — done\n";
          done_.Set();
          return;
        }

        if (!loop->SupportsEdgeTriggered()) {
          loop->RearmSocket(fd, base::kSocketEventReadable);
        }
      } else if (!span_or.ok() &&
                 span_or.status().code() != absl::StatusCode::kUnavailable) {
        // Real error.
        loop->UnregisterSocket(fd);
        base::Close(fd);
        fd_ = base::kInvalidSocketFd;
        done_.Set();
      } else {
        // kUnavailable (EAGAIN) on non-blocking read — re-arm.
        if (!loop->SupportsEdgeTriggered()) {
          loop->RearmSocket(fd, base::kSocketEventReadable);
        }
      }
    }

    if (events & base::kSocketEventError) {
      std::cerr << "[" << name_ << "] socket error\n";
      loop->UnregisterSocket(fd);
      base::Close(fd);
      fd_ = base::kInvalidSocketFd;
      done_.Set();
    }
  }

  const std::string name_;
  const base::SocketAddress server_addr_;
  base::Executor executor_;

  base::SocketFd fd_ = base::kInvalidSocketFd;
  std::vector<std::string> messages_;
  int expected_echoes_ = 0;
  int echoes_received_ = 0;

  base::Event done_;
  std::atomic<size_t> bytes_received_{0};
};

// ============================================================
//  Demo helpers
// ============================================================

base::SocketAddress LocalhostAddr(uint16_t port) {
  return base::SocketAddress(base::IpAddress::Loopback4(), port);
}

// ============================================================
//  Demo 1 – Single client, multiple short messages
//
//  Client sends 5 "Hello #N" strings.
//  Server echoes each one back.
//  Demonstrates basic event-driven read/write flow.
// ============================================================
void Demo1_SingleClientEcho() {
  PrintSection("Demo 1 — Single client, multiple short messages");

  TcpEchoServer server(0 /*auto port*/, 1);
  if (!server.Start()) {
    std::cerr << "Server failed to start\n";
    return;
  }

  std::vector<std::string> msgs;
  for (int i = 1; i <= 5; ++i) {
    msgs.push_back("Hello from Demo1, message #" + std::to_string(i));
  }

  TcpClient client("Client", LocalhostAddr(server.port()));
  if (!client.ConnectAndSend(msgs)) {
    std::cerr << "Client failed to connect\n";
    return;
  }

  if (!client.WaitDone(base::TimeDelta::Seconds(5))) {
    std::cerr << "Client timed out waiting for echoes\n";
    return;
  }
  server.WaitDone(base::TimeDelta::Seconds(2));

  std::cout << "\n[summary] bytes echoed by server : " << server.bytes_echoed()
            << "\n"
            << "[summary] bytes received by client: " << client.bytes_received()
            << "\n";
}

// ============================================================
//  Demo 2 – Large payload (32 KB)
//
//  Client sends one large buffer.  The server may receive it in multiple
//  chunks, demonstrating how ReadEventLoopOnce fires multiple times.
// ============================================================
void Demo2_LargePayload() {
  PrintSection("Demo 2 — Large payload (32 KB)");

  constexpr size_t kPayloadSize = 32 * 1024;

  // Build payload: fill with a repeating ASCII pattern.
  std::string payload(kPayloadSize, '\0');
  for (size_t i = 0; i < kPayloadSize; ++i) {
    payload[i] = static_cast<char>('A' + (i % 26));
  }

  TcpEchoServer server(0, 1);
  if (!server.Start())
    return;

  TcpClient client("BigClient", LocalhostAddr(server.port()));
  // For a large payload the echo may come back in chunks; we treat the whole
  // thing as one logical "message" and count bytes until total received.
  // Override expected echoes: we count raw bytes, so set messages = {payload}.
  if (!client.ConnectAndSend({payload})) {
    std::cerr << "BigClient failed to connect\n";
    return;
  }

  if (!client.WaitDone(base::TimeDelta::Seconds(10))) {
    std::cerr << "BigClient timed out\n";
    return;
  }
  server.WaitDone(base::TimeDelta::Seconds(2));

  std::cout << "\n[summary] sent     : " << kPayloadSize << " bytes\n"
            << "[summary] echoed   : " << server.bytes_echoed() << " bytes\n"
            << "[summary] received : " << client.bytes_received() << " bytes\n";
}

// ============================================================
//  Demo 3 – Multiple concurrent clients
//
//  Three clients connect to the same server simultaneously.
//  Each sends a unique greeting.  The server handles all of them on its
//  single event-loop thread through the same OnSocketEvent dispatcher.
// ============================================================
void Demo3_MultipleClients() {
  PrintSection("Demo 3 — Three concurrent clients");

  constexpr int kClientCount = 3;
  TcpEchoServer server(0, kClientCount);
  if (!server.Start())
    return;

  std::vector<std::unique_ptr<TcpClient>> clients;
  for (int i = 0; i < kClientCount; ++i) {
    auto name = "Client-" + std::to_string(i + 1);
    auto c = std::make_unique<TcpClient>(name, LocalhostAddr(server.port()));
    std::vector<std::string> msgs = {"I am " + name +
                                     " — greetings from Demo3!"};
    if (!c->ConnectAndSend(msgs)) {
      std::cerr << name << " failed to connect\n";
    }
    clients.push_back(std::move(c));
  }

  // Wait for every client to receive its echo.
  for (auto& c : clients) {
    if (!c->WaitDone(base::TimeDelta::Seconds(5))) {
      std::cerr << "A client timed out\n";
    }
  }
  server.WaitDone(base::TimeDelta::Seconds(5));

  std::cout << "\n[summary] total bytes echoed by server: "
            << server.bytes_echoed() << "\n";
}

}  // namespace

// ============================================================
//  main
// ============================================================

int main() {
#if defined(_WIN32)
  // Set console output to UTF-8 so Unicode characters (box-drawing, em-dash,
  // ellipsis, etc.) are displayed correctly on Windows terminals.
  SetConsoleOutputCP(CP_UTF8);

  // Initialize Winsock.
  WSADATA wsa_data;
  if (int err = WSAStartup(MAKEWORD(2, 2), &wsa_data); err != 0) {
    std::cerr << "WSAStartup failed: " << err << "\n";
    return 1;
  }
#endif

  Demo1_SingleClientEcho();
  Demo2_LargePayload();
  Demo3_MultipleClients();

  std::cout << "\nAll demos completed.\n";

#if defined(_WIN32)
  WSACleanup();
#endif
  return 0;
}
