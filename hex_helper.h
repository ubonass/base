#ifndef BASE_HEX_HELPER_H
#define BASE_HEX_HELPER_H

#include <cstdint>
#include "absl/strings/string_view.h"
#include "absl/types/optional.h"
#include <string>
#include <vector>

#include "absl/types/span.h"

// ---------------------------------------------------------------------------
// base — hexadecimal encode / decode utilities
//
// BytesToHexString converts arbitrary bytes to a lowercase hex string.
// HexStringToBytes converts a hex string back to raw bytes.
//
// Quick reference:
//
//   // 1. Encode a byte array
//   const uint8_t kData[] = {0xDE, 0xAD, 0xBE, 0xEF};
//   std::string hex = base::BytesToHexString(kData);
//   // hex == "deadbeef"
//
//   // 2. Encode a binary string (e.g. from a struct cast to bytes)
//   MyStruct s = ...;
//   std::string hex = base::BytesToHexString(
//       absl::string_view(reinterpret_cast<const char*>(&s), sizeof(s)));
//
//   // 3. Decode to std::vector<uint8_t>
//   auto bytes = base::HexStringToBytes("deadbeef");
//   if (!bytes) { /* invalid hex */ }
//   // (*bytes)[0] == 0xDE, (*bytes)[1] == 0xAD, ...
//
//   // 4. Decode into a fixed-size struct
//   auto bytes = base::HexStringToBytes(hex_from_env);
//   if (!bytes || bytes->size() != sizeof(MyStruct)) { /* error */ }
//   MyStruct s;
//   std::memcpy(&s, bytes->data(), sizeof(s));
//
// Error handling:
//   HexStringToBytes returns absl::nullopt when the input has odd length
//   or contains characters outside [0-9 a-f A-F].
// ---------------------------------------------------------------------------

namespace base {

// ---------------------------------------------------------------------------
// Encoding — bytes → hex string
//
// Both overloads produce a lowercase hexadecimal string.
// E.g.  {0xDE, 0xAD} → "dead"
//       "\xDE\xAD"    → "dead"
// ---------------------------------------------------------------------------
std::string BytesToHexString(absl::Span<const uint8_t> bytes);
std::string BytesToHexString(absl::string_view bytes);

// ---------------------------------------------------------------------------
// Decoding — hex string → bytes
//
// Returns absl::nullopt when |hex| has odd length or contains non-hex
// characters; on success the contained value holds the raw byte sequence.
// ---------------------------------------------------------------------------
absl::optional<std::vector<uint8_t>> HexStringToBytes(absl::string_view hex);

}  // namespace base

#endif  // BASE_HEX_HELPER_H
