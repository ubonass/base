#include "hex_helper.h"

#include "absl/strings/escaping.h"

namespace base {

std::string BytesToHexString(absl::Span<const uint8_t> bytes) {
  return absl::BytesToHexString(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string BytesToHexString(std::string_view bytes) {
  return absl::BytesToHexString(bytes);
}

std::optional<std::vector<uint8_t>> HexStringToBytes(std::string_view hex) {
  std::string out;
  if (!absl::HexStringToBytes(hex, &out)) {
    return std::nullopt;
  }
  return std::vector<uint8_t>(out.begin(), out.end());
}

}  // namespace base
