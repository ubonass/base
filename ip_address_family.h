#ifndef BASE_IP_ADDRESS_FAMILY_H_
#define BASE_IP_ADDRESS_FAMILY_H_

namespace base {
// IP address family type used in QUIC. This hides platform dependant IP address
// family types.
enum class IpAddressFamily {
  IP_V4,
  IP_V6,
  IP_UNSPEC,
};

int ToPlatformAddressFamily(IpAddressFamily family);
IpAddressFamily FromPlatformAddressFamily(int family);

}  // namespace base

#endif