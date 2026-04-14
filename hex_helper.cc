#include "hex_helper.h"

#include "absl/strings/escaping.h"

namespace base {

std::string BytesToHexString(absl::Span<const uint8_t> bytes) {
  return absl::BytesToHexString(absl::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string BytesToHexString(absl::string_view bytes) {
  return absl::BytesToHexString(bytes);
}

absl::optional<std::vector<uint8_t>> HexStringToBytes(absl::string_view hex) {
  // Validate: hex string must have even length and only hex digits.
  if (hex.size() % 2 != 0) {
    return absl::nullopt;
  }
  
  for (char c : hex) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return absl::nullopt;
    }
  }
#if defined(ABSL_LTS_RELEASE_VERSION) && ABSL_LTS_RELEASE_VERSION >= 20240116
  // absl >= 20240116: HexStringToBytes(sv, out*) -> bool
  std::string out;
  if (!absl::HexStringToBytes(hex, &out)) {
    return absl::nullopt;
  }
#else
  // absl <= 20220623: HexStringToBytes(sv) -> std::string
  std::string out = absl::HexStringToBytes(hex);
#endif
  return std::vector<uint8_t>(out.begin(), out.end());
}

}  // namespace base
