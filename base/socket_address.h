#ifndef BASE_SOCKET_ADDRESS_H_
#define BASE_SOCKET_ADDRESS_H_
#include <string>

#include "ip_address.h"

namespace base {

// A class representing a socket endpoint address (i.e., IP address plus a
// port) in QUIC.
class SocketAddress {
 public:
  SocketAddress() {}
  SocketAddress(IpAddress address, uint16_t port);
  explicit SocketAddress(const struct sockaddr_storage& saddr);
  explicit SocketAddress(const sockaddr* saddr, socklen_t len);
  SocketAddress(const SocketAddress& other) = default;
  SocketAddress& operator=(const SocketAddress& other) = default;
  SocketAddress& operator=(SocketAddress&& other) = default;
  friend bool operator==(const SocketAddress& lhs, const SocketAddress& rhs);
  friend bool operator!=(const SocketAddress& lhs, const SocketAddress& rhs);

  bool IsInitialized() const;
  std::string ToString() const;

  // TODO(ericorth): Convert usage over to socket_api::GetSocketAddress() and
  // remove.
  int FromSocket(int fd);

  SocketAddress Normalized() const;

  IpAddress host() const;
  uint16_t port() const;
  sockaddr_storage generic_address() const;

  // Hashes this address to an uint32_t.
  uint32_t Hash() const;

 private:
  IpAddress host_;
  uint16_t port_ = 0;
};

inline std::ostream& operator<<(std::ostream& os, const SocketAddress address) {
  os << address.ToString();
  return os;
}

class SocketAddressHash {
 public:
  size_t operator()(SocketAddress const& address) const noexcept {
    return address.Hash();
  }
};

}  // namespace base

#endif  // BASE_SOCKET_ADDRESS_H_