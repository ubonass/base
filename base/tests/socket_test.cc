// Copyright 2022 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "io/socket.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "ip_address.h"
#include "ip_address_family.h"
#include "socket_address.h"

#if defined(_WIN32)
#include <winsock2.h>
#endif

using namespace base;      // NOLINT
using namespace base::io;  // NOLINT

// ---------------------------------------------------------------------------
// Windows: initialise Winsock before any test runs.
// ---------------------------------------------------------------------------
#if defined(_WIN32)
class WinsockEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    WSADATA wsa_data;
    ASSERT_EQ(WSAStartup(MAKEWORD(2, 2), &wsa_data), 0) << "WSAStartup failed";
  }
  void TearDown() override { WSACleanup(); }
};

// GTest deletes environments after the test program exits.
const ::testing::Environment* const kWinsockEnv =
    ::testing::AddGlobalTestEnvironment(new WinsockEnvironment);
#endif  // defined(_WIN32)

// ---------------------------------------------------------------------------
// Helper: IsOk() returns a GTest AssertionResult for Status / StatusOr<T>.
// ---------------------------------------------------------------------------
template <typename T>
::testing::AssertionResult IsOk(const T& s) {
  if (s.ok()) {
    return ::testing::AssertionSuccess();
  }
  if constexpr (std::is_same_v<std::decay_t<T>, absl::Status>) {
    return ::testing::AssertionFailure() << s.ToString();
  } else {
    return ::testing::AssertionFailure() << s.status().ToString();
  }
}

#define EXPECT_OK(expr) EXPECT_TRUE(IsOk(expr))
#define ASSERT_OK(expr) ASSERT_TRUE(IsOk(expr))

// ---------------------------------------------------------------------------
// Test helpers
// ---------------------------------------------------------------------------

static SocketFd CreateTestSocket(SocketProtocol protocol,
                                 bool blocking = true) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, protocol, blocking);
  if (!sock.ok()) {
    ADD_FAILURE() << "CreateSocket failed: " << sock.status().ToString();
    return kInvalidSocketFd;
  }
  return *sock;
}

// ---------------------------------------------------------------------------
// CreateSocket / Close
// ---------------------------------------------------------------------------

TEST(SocketTest, CreateAndCloseUdp) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kUdp);
  ASSERT_OK(sock);
  EXPECT_OK(Close(*sock));
}

TEST(SocketTest, CreateAndCloseTcp) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kTcp);
  ASSERT_OK(sock);
  EXPECT_OK(Close(*sock));
}

TEST(SocketTest, CreateAndCloseRaw) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kRawIp);
  if (!sock.ok()) {
    // Raw sockets require elevated privileges; skip gracefully.
    GTEST_SKIP() << "Raw socket not available: " << sock.status();
  }
  EXPECT_OK(Close(*sock));
}

TEST(SocketTest, CreateNonBlocking) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kUdp,
                   /*blocking=*/false);
  ASSERT_OK(sock);
  EXPECT_OK(Close(*sock));
}

// ---------------------------------------------------------------------------
// SetSocketBlocking
// ---------------------------------------------------------------------------

TEST(SocketTest, SetSocketBlockingToNonBlocking) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(SetSocketBlocking(fd, /*blocking=*/false));
  EXPECT_OK(Close(fd));
}

TEST(SocketTest, SetSocketBlockingToBlocking) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/false);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(SetSocketBlocking(fd, /*blocking=*/true));
  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// Buffer sizes
// ---------------------------------------------------------------------------

TEST(SocketTest, SetReceiveBufferSize) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(SetReceiveBufferSize(fd, /*size=*/4096));
  EXPECT_OK(Close(fd));
}

TEST(SocketTest, SetSendBufferSize) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(SetSendBufferSize(fd, /*size=*/4096));
  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// SetIpHeaderIncluded
// ---------------------------------------------------------------------------

TEST(SocketTest, SetIpHeaderIncludedForRaw) {
  absl::StatusOr<SocketFd> sock =
      CreateSocket(IpAddressFamily::IP_V4, SocketProtocol::kRawIp,
                   /*blocking=*/true);
  if (!sock.ok()) {
    GTEST_SKIP() << "Raw socket requires elevated privileges.";
  }

  EXPECT_OK(SetIpHeaderIncluded(*sock, IpAddressFamily::IP_V4,
                                /*ip_header_included=*/true));
  EXPECT_OK(SetIpHeaderIncluded(*sock, IpAddressFamily::IP_V4,
                                /*ip_header_included=*/false));
  EXPECT_OK(Close(*sock));
}

// ---------------------------------------------------------------------------
// GetSocketError
// ---------------------------------------------------------------------------

TEST(SocketTest, GetSocketErrorOnFreshSocket) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  // No pending error on a freshly created socket.
  EXPECT_OK(GetSocketError(fd));
  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// Bind / GetSocketAddress
// ---------------------------------------------------------------------------

TEST(SocketTest, BindUdp) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));
  EXPECT_OK(Close(fd));
}

TEST(SocketTest, BindTcp) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kTcp);
  ASSERT_NE(fd, kInvalidSocketFd);

  EXPECT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));
  EXPECT_OK(Close(fd));
}

TEST(SocketTest, GetSocketAddressAfterBind) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  ASSERT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  absl::StatusOr<SocketAddress> addr = GetSocketAddress(fd);
  ASSERT_OK(addr);
  EXPECT_TRUE(addr->IsInitialized());
  EXPECT_EQ(addr->host(), IpAddress::Loopback4());
  // The kernel assigns a non-zero ephemeral port when binding to port 0.
  EXPECT_NE(addr->port(), 0);

  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// Listen / Accept
// ---------------------------------------------------------------------------

TEST(SocketTest, ListenTcp) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kTcp);
  ASSERT_NE(fd, kInvalidSocketFd);

  ASSERT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));
  EXPECT_OK(Listen(fd, /*backlog=*/5));
  EXPECT_OK(Close(fd));
}

TEST(SocketTest, AcceptNonBlockingNoConnection) {
  // Non-blocking listener with nothing connecting — expect kUnavailable.
  SocketFd fd = CreateTestSocket(SocketProtocol::kTcp, /*blocking=*/false);
  ASSERT_NE(fd, kInvalidSocketFd);

  ASSERT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));
  ASSERT_OK(Listen(fd, /*backlog=*/5));

  absl::StatusOr<AcceptResult> result = Accept(fd);
  EXPECT_EQ(result.status().code(), absl::StatusCode::kUnavailable)
      << "Expected kUnavailable, got: " << result.status();

  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// Receive / Peek
// ---------------------------------------------------------------------------

TEST(SocketTest, ReceiveNonBlockingNoData) {
  // Non-blocking UDP socket with no data — expect kUnavailable.
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/false);
  ASSERT_NE(fd, kInvalidSocketFd);

  // Windows: recv() on an unbound connectionless socket fails.
  ASSERT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  std::string buffer(100, '\0');
  absl::StatusOr<absl::Span<char>> result = Receive(fd, absl::MakeSpan(buffer));
  EXPECT_EQ(result.status().code(), absl::StatusCode::kUnavailable)
      << "Expected kUnavailable, got: " << result.status();

  EXPECT_OK(Close(fd));
}

TEST(SocketTest, PeekNonBlockingNoData) {
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/false);
  ASSERT_NE(fd, kInvalidSocketFd);

  ASSERT_OK(Bind(fd, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  std::string buffer(100, '\0');
  absl::StatusOr<absl::Span<char>> result =
      Receive(fd, absl::MakeSpan(buffer), /*peek=*/true);
  EXPECT_EQ(result.status().code(), absl::StatusCode::kUnavailable)
      << "Expected kUnavailable, got: " << result.status();

  EXPECT_OK(Close(fd));
}

// ---------------------------------------------------------------------------
// Connect
// ---------------------------------------------------------------------------

TEST(SocketTest, ConnectUdp) {
  // UDP connect just records the default peer address — no actual handshake.
  SocketFd fd = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(fd, kInvalidSocketFd);

  // Bind a server socket first so we have a real destination port.
  SocketFd server = CreateTestSocket(SocketProtocol::kUdp);
  ASSERT_NE(server, kInvalidSocketFd);
  ASSERT_OK(Bind(server, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));
  absl::StatusOr<SocketAddress> server_addr = GetSocketAddress(server);
  ASSERT_OK(server_addr);

  EXPECT_OK(Connect(fd, *server_addr));

  EXPECT_OK(Close(fd));
  EXPECT_OK(Close(server));
}

// ---------------------------------------------------------------------------
// UDP send / receive round-trip
// ---------------------------------------------------------------------------

TEST(SocketTest, UdpSendToAndReceive) {
  // Server: bound blocking UDP socket.
  SocketFd server = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(server, kInvalidSocketFd);
  ASSERT_OK(Bind(server, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  absl::StatusOr<SocketAddress> server_addr = GetSocketAddress(server);
  ASSERT_OK(server_addr);

  // Client: unbound UDP socket.
  SocketFd client = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(client, kInvalidSocketFd);

  // Send 4 bytes from client to server.
  const char kPayload[] = {1, 2, 3, 4};
  absl::StatusOr<absl::string_view> send_result = SendTo(
      client, *server_addr, absl::string_view(kPayload, sizeof(kPayload)));
  ASSERT_OK(send_result);
  // All bytes sent — returned remainder must be empty.
  EXPECT_EQ(send_result->size(), 0u);

  // Receive on the server.
  std::string recv_buf(64, '\0');
  absl::StatusOr<absl::Span<char>> recv_result =
      Receive(server, absl::MakeSpan(recv_buf));
  ASSERT_OK(recv_result);
  ASSERT_EQ(recv_result->size(), sizeof(kPayload));
  EXPECT_EQ(std::memcmp(recv_result->data(), kPayload, sizeof(kPayload)), 0);

  EXPECT_OK(Close(client));
  EXPECT_OK(Close(server));
}

TEST(SocketTest, UdpSendAfterConnect) {
  // Server: bound blocking UDP socket.
  SocketFd server = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(server, kInvalidSocketFd);
  ASSERT_OK(Bind(server, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  absl::StatusOr<SocketAddress> server_addr = GetSocketAddress(server);
  ASSERT_OK(server_addr);

  // Client: connected UDP socket — no need to specify destination in Send().
  SocketFd client = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(client, kInvalidSocketFd);
  ASSERT_OK(Connect(client, *server_addr));

  const char kPayload[] = {5, 6, 7, 8};
  absl::StatusOr<absl::string_view> send_result =
      Send(client, absl::string_view(kPayload, sizeof(kPayload)));
  ASSERT_OK(send_result);
  EXPECT_EQ(send_result->size(), 0u);

  // Receive on the server.
  std::string recv_buf(64, '\0');
  absl::StatusOr<absl::Span<char>> recv_result =
      Receive(server, absl::MakeSpan(recv_buf));
  ASSERT_OK(recv_result);
  ASSERT_EQ(recv_result->size(), sizeof(kPayload));
  EXPECT_EQ(std::memcmp(recv_result->data(), kPayload, sizeof(kPayload)), 0);

  EXPECT_OK(Close(client));
  EXPECT_OK(Close(server));
}

TEST(SocketTest, UdpPeekDoesNotConsumeData) {
  SocketFd server = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(server, kInvalidSocketFd);
  ASSERT_OK(Bind(server, SocketAddress(IpAddress::Loopback4(), /*port=*/0)));

  absl::StatusOr<SocketAddress> server_addr = GetSocketAddress(server);
  ASSERT_OK(server_addr);

  SocketFd client = CreateTestSocket(SocketProtocol::kUdp, /*blocking=*/true);
  ASSERT_NE(client, kInvalidSocketFd);

  const char kPayload[] = {9, 8, 7};
  absl::StatusOr<absl::string_view> send_result = SendTo(
      client, *server_addr, absl::string_view(kPayload, sizeof(kPayload)));
  ASSERT_OK(send_result);

  // First receive with peek — data must still be available afterwards.
  std::string peek_buf(64, '\0');
  absl::StatusOr<absl::Span<char>> peek_result =
      Receive(server, absl::MakeSpan(peek_buf), /*peek=*/true);
  ASSERT_OK(peek_result);
  ASSERT_EQ(peek_result->size(), sizeof(kPayload));

  // Second receive (no peek) — must return the same data.
  std::string recv_buf(64, '\0');
  absl::StatusOr<absl::Span<char>> recv_result =
      Receive(server, absl::MakeSpan(recv_buf));
  ASSERT_OK(recv_result);
  ASSERT_EQ(recv_result->size(), sizeof(kPayload));
  EXPECT_EQ(std::memcmp(recv_result->data(), kPayload, sizeof(kPayload)), 0);

  EXPECT_OK(Close(client));
  EXPECT_OK(Close(server));
}
