#pragma once

#include <cstddef>
#include <string_view>

// Shared UTF-8 validation for the JSON core, compact_json(), and codec.
namespace scrydantic::detail {

// Sequence length and allowed 2nd-byte range (Unicode Table 3-7); length 0 = invalid.
struct utf8_lead {
  std::size_t length{};
  unsigned int low{};
  unsigned int high{};
};

[[nodiscard]] constexpr utf8_lead utf8_lead_of(const unsigned char byte) noexcept {
  if (byte < 0xC2U) {
    return {};
  }
  if (byte <= 0xDFU) {
    return {.length = 2, .low = 0x80U, .high = 0xBFU};
  }
  if (byte <= 0xEFU) {
    // E0 would be overlong below A0; ED above 9F encodes a surrogate.
    return {.length = 3,
            .low = byte == 0xE0U ? 0xA0U : 0x80U,
            .high = byte == 0xEDU ? 0x9FU : 0xBFU};
  }
  if (byte <= 0xF4U) {
    // F0 would be overlong below 90; F4 above 8F is past U+10FFFF.
    return {.length = 4,
            .low = byte == 0xF0U ? 0x90U : 0x80U,
            .high = byte == 0xF4U ? 0x8FU : 0xBFU};
  }
  return {};
}

[[nodiscard]] constexpr bool utf8_follows(const char* const sequence,
                                          const utf8_lead& expected,
                                          const std::size_t length) noexcept {
  if (length < 2) {
    return true;
  }
  const auto second = static_cast<unsigned char>(sequence[1]);
  if (second < expected.low || second > expected.high) {
    return false;
  }
  for (std::size_t index = 2; index < length; ++index) {
    const auto continuation = static_cast<unsigned char>(sequence[index]);
    if (continuation < 0x80U || continuation > 0xBFU) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] constexpr std::size_t
utf8_sequence_length(const std::string_view text) noexcept {
  const auto expected = utf8_lead_of(static_cast<unsigned char>(text.front()));
  if (expected.length == 0 || text.size() < expected.length ||
      !utf8_follows(text.data(), expected, expected.length)) {
    return 0;
  }
  return expected.length;
}

[[nodiscard]] constexpr bool is_utf8(std::string_view text) noexcept {
  while (!text.empty()) {
    std::size_t length = 1;
    if (static_cast<unsigned char>(text.front()) >= 0x80U) {
      length = utf8_sequence_length(text);
      if (length == 0) {
        return false;
      }
    }
    text.remove_prefix(length);
  }
  return true;
}

} // namespace scrydantic::detail
