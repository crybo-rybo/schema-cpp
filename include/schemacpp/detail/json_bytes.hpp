#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Strict RFC 4648 Section 4 base64 codec (standard alphabet, mandatory '=' padding,
// canonical zero trailing pad bits).
namespace schemacpp::detail {

inline constexpr std::string_view base64_alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline constexpr std::uint8_t invalid_base64 = 0xFFU;

inline constexpr std::array<std::uint8_t, 256> base64_values = [] consteval {
  std::array<std::uint8_t, 256> table{};
  table.fill(invalid_base64);
  for (std::size_t index = 0; index < base64_alphabet.size(); ++index) {
    table[static_cast<unsigned char>(base64_alphabet[index])] =
        static_cast<std::uint8_t>(index);
  }
  return table;
}();

[[nodiscard]] constexpr std::uint8_t base64_sextet(const char character) noexcept {
  return base64_values[static_cast<unsigned char>(character)];
}

[[nodiscard]] constexpr std::uint8_t byte_value(const std::byte value) noexcept {
  return std::to_integer<std::uint8_t>(value);
}

constexpr void append_base64(std::string& output,
                             const std::span<const std::byte> bytes) {
  if (bytes.empty()) {
    return;
  }
  const std::size_t full_groups = bytes.size() / 3U;
  const std::size_t remainder = bytes.size() % 3U;
  const std::size_t encoded_size = (full_groups + (remainder != 0U ? 1U : 0U)) * 4U;
  output.reserve(output.size() + encoded_size);

  const std::size_t full_bytes = full_groups * 3U;
  for (std::size_t index = 0; index < full_bytes; index += 3U) {
    const unsigned b0 = byte_value(bytes[index]);
    const unsigned b1 = byte_value(bytes[index + 1U]);
    const unsigned b2 = byte_value(bytes[index + 2U]);
    output.push_back(base64_alphabet[b0 >> 2U]);
    output.push_back(base64_alphabet[((b0 & 0x03U) << 4U) | (b1 >> 4U)]);
    output.push_back(base64_alphabet[((b1 & 0x0FU) << 2U) | (b2 >> 6U)]);
    output.push_back(base64_alphabet[b2 & 0x3FU]);
  }
  if (remainder == 1U) {
    const unsigned b0 = byte_value(bytes[full_bytes]);
    output.push_back(base64_alphabet[b0 >> 2U]);
    output.push_back(base64_alphabet[(b0 & 0x03U) << 4U]);
    output.push_back('=');
    output.push_back('=');
  } else if (remainder == 2U) {
    const unsigned b0 = byte_value(bytes[full_bytes]);
    const unsigned b1 = byte_value(bytes[full_bytes + 1U]);
    output.push_back(base64_alphabet[b0 >> 2U]);
    output.push_back(base64_alphabet[((b0 & 0x03U) << 4U) | (b1 >> 4U)]);
    output.push_back(base64_alphabet[(b1 & 0x0FU) << 2U]);
    output.push_back('=');
  }
}

[[nodiscard]] constexpr std::string
encode_base64(const std::span<const std::byte> bytes) {
  std::string output{};
  append_base64(output, bytes);
  return output;
}

[[nodiscard]] constexpr bool decode_base64_tail(const std::string_view tail,
                                                std::vector<std::byte>& output) {
  const std::uint8_t v0 = base64_sextet(tail[0]);
  const std::uint8_t v1 = base64_sextet(tail[1]);
  if (v0 == invalid_base64 || v1 == invalid_base64) {
    return false;
  }
  if (tail[2] == '=') {
    if (tail[3] != '=' || (v1 & 0x0FU) != 0U) {
      return false;
    }
    output.push_back(static_cast<std::byte>((v0 << 2U) | (v1 >> 4U)));
    return true;
  }
  const std::uint8_t v2 = base64_sextet(tail[2]);
  if (v2 == invalid_base64) {
    return false;
  }
  if (tail[3] == '=') {
    if ((v2 & 0x03U) != 0U) {
      return false;
    }
    output.push_back(static_cast<std::byte>((v0 << 2U) | (v1 >> 4U)));
    output.push_back(static_cast<std::byte>(((v1 & 0x0FU) << 4U) | (v2 >> 2U)));
    return true;
  }
  const std::uint8_t v3 = base64_sextet(tail[3]);
  if (v3 == invalid_base64) {
    return false;
  }
  output.push_back(static_cast<std::byte>((v0 << 2U) | (v1 >> 4U)));
  output.push_back(static_cast<std::byte>(((v1 & 0x0FU) << 4U) | (v2 >> 2U)));
  output.push_back(static_cast<std::byte>(((v2 & 0x03U) << 6U) | v3));
  return true;
}

[[nodiscard]] constexpr std::optional<std::vector<std::byte>>
decode_base64(const std::string_view text) {
  if (text.empty()) {
    return std::vector<std::byte>{};
  }
  if (text.size() % 4U != 0U) {
    return std::nullopt;
  }
  const std::size_t padding =
      text.back() == '=' ? (text[text.size() - 2U] == '=' ? 2U : 1U) : 0U;
  std::vector<std::byte> output{};
  output.reserve(((text.size() / 4U) * 3U) - padding);

  const std::size_t body = text.size() - 4U;
  for (std::size_t index = 0; index < body; index += 4U) {
    const std::uint8_t v0 = base64_sextet(text[index]);
    const std::uint8_t v1 = base64_sextet(text[index + 1U]);
    const std::uint8_t v2 = base64_sextet(text[index + 2U]);
    const std::uint8_t v3 = base64_sextet(text[index + 3U]);
    if ((v0 | v1 | v2 | v3) >= 64U) {
      return std::nullopt;
    }
    output.push_back(static_cast<std::byte>((v0 << 2U) | (v1 >> 4U)));
    output.push_back(static_cast<std::byte>(((v1 & 0x0FU) << 4U) | (v2 >> 2U)));
    output.push_back(static_cast<std::byte>(((v2 & 0x03U) << 6U) | v3));
  }
  if (!decode_base64_tail(text.substr(body, 4U), output)) {
    return std::nullopt;
  }
  return output;
}

} // namespace schemacpp::detail
