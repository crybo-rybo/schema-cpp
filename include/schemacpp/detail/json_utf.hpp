#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

// Shared UTF-8 validation for the JSON core, compact_json(), and codec.
namespace schemacpp::detail {

// SWAR 8-byte string scan; bytes_below/bytes_equal assume bound <= 0x80.
inline constexpr std::size_t word_size = sizeof(std::uint64_t);
inline constexpr std::uint64_t byte_ones = 0x0101010101010101U;
inline constexpr std::uint64_t byte_highs = 0x8080808080808080U;

[[nodiscard]] inline std::uint64_t load_word(const char* bytes) noexcept {
  std::uint64_t word = 0;
  std::memcpy(&word, bytes, word_size);
  // A borrow can mark the next more significant byte too. Scan low to
  // high so the first marked byte always identifies a real match.
  if constexpr (std::endian::native == std::endian::big) {
    return std::byteswap(word);
  }
  return word;
}

[[nodiscard]] inline constexpr std::uint64_t
bytes_below(const std::uint64_t word, const std::uint64_t bound) noexcept {
  return (word - (byte_ones * bound)) & ~word & byte_highs;
}

[[nodiscard]] inline constexpr std::uint64_t
bytes_equal(const std::uint64_t word, const unsigned char byte) noexcept {
  return bytes_below(word ^ (byte_ones * byte), 1U);
}

[[nodiscard]] inline constexpr std::uint64_t
escape_mask(const std::uint64_t word) noexcept {
  return bytes_below(word, 0x20U) | bytes_equal(word, '"') | bytes_equal(word, '\\');
}

[[nodiscard]] inline constexpr std::uint64_t
non_plain_mask(const std::uint64_t word) noexcept {
  return (word & byte_highs) | escape_mask(word);
}

[[nodiscard]] inline constexpr std::size_t
first_marked_byte(const std::uint64_t mask) noexcept {
  return static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
}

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

[[nodiscard]] inline bool is_utf8_runtime(const char* cursor,
                                          const char* const end) noexcept {
  constexpr std::uint64_t high_bits = 0x8080808080808080ULL;
  while (end - cursor >= 32) {
    std::uint64_t w0 = 0;
    std::uint64_t w1 = 0;
    std::uint64_t w2 = 0;
    std::uint64_t w3 = 0;
    std::memcpy(&w0, cursor, 8);
    std::memcpy(&w1, cursor + 8, 8);
    std::memcpy(&w2, cursor + 16, 8);
    std::memcpy(&w3, cursor + 24, 8);
    if (((w0 | w1 | w2 | w3) & high_bits) != 0U) {
      break;
    }
    cursor += 32;
  }
  while (cursor != end) {
    if (end - cursor >= 8) {
      std::uint64_t word = 0;
      std::memcpy(&word, cursor, 8);
      const std::uint64_t high = word & high_bits;
      if (high == 0U) {
        cursor += 8;
        continue;
      }
      if constexpr (std::endian::native == std::endian::little) {
        cursor += static_cast<std::size_t>(std::countr_zero(high)) >> 3U;
      } else {
        cursor += static_cast<std::size_t>(std::countl_zero(high)) >> 3U;
      }
    } else if (static_cast<unsigned char>(*cursor) < 0x80U) {
      ++cursor;
      continue;
    }
    const auto length =
        utf8_sequence_length({cursor, static_cast<std::size_t>(end - cursor)});
    if (length == 0) {
      return false;
    }
    cursor += length;
  }
  return true;
}

[[nodiscard]] constexpr bool is_utf8(std::string_view text) noexcept {
  if !consteval {
    return is_utf8_runtime(text.data(), text.data() + text.size());
  }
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

} // namespace schemacpp::detail
