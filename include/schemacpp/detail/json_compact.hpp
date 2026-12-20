#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_utf.hpp>
#include <string>
#include <string_view>
#include <utility>

// Constexpr JSON whitespace stripper matching JsonView::parse() grammar/UTF-8/depth.
namespace schemacpp::detail {

[[nodiscard]] constexpr bool is_json_digit(const char character) noexcept {
  return character >= '0' && character <= '9';
}

[[nodiscard]] constexpr exact_decimal significand_of(const std::string_view spelling) {
  exact_decimal value{};
  bool in_fraction = false;
  for (const char character : spelling) {
    if (character == '.') {
      in_fraction = true;
    } else if (is_json_digit(character)) {
      if (character != '0' || !value.digits.empty()) {
        value.digits.push_back(character);
      }
      value.exponent -= in_fraction ? 1 : 0;
    }
  }
  return value;
}

[[nodiscard]] constexpr std::optional<std::int64_t>
significand_top(const std::string_view spelling) noexcept {
  std::int64_t top = 0;
  bool significant = false;
  bool in_fraction = false;
  for (const char character : spelling) {
    if (character == '.') {
      in_fraction = true;
    } else if (is_json_digit(character)) {
      significant = significant || character != '0';
      top += significant ? 1 : 0;
      top -= in_fraction ? 1 : 0;
    }
  }
  if (!significant) {
    return std::nullopt;
  }
  return top;
}

// Exponent capped beyond any text length that could offset it.
[[nodiscard]] constexpr std::int64_t
exponent_of(const std::string_view spelling) noexcept {
  constexpr std::int64_t limit = 1'000'000'000'000'000;
  std::int64_t exponent = 0;
  for (const char character : spelling) {
    if (is_json_digit(character) && exponent < limit) {
      exponent = (exponent * 10) + (character - '0');
    }
  }
  return spelling.starts_with('-') ? -exponent : exponent;
}

// Rejects numbers overflowing to inf or underflowing non-zero to 0 (ties to even).
[[nodiscard]] constexpr bool rounds_to_finite_double(const std::string_view spelling) {
  const auto split = std::min(spelling.find_first_of("eE"), spelling.size());
  const auto significand = spelling.substr(0, split);
  const auto significand_digits = significand_top(significand);
  if (!significand_digits) {
    return true;
  }
  const auto exponent =
      split < spelling.size() ? exponent_of(spelling.substr(split + 1)) : 0;
  // Value is in [10^(top - 1), 10^top); double max < 10^309, min > 10^-324.
  const auto top = *significand_digits + exponent;
  if (top > -322 && top <= 308) {
    return true;
  }
  if (top > 309 || top < -323) {
    return false;
  }
  auto value = significand_of(significand);
  value.exponent += static_cast<int>(exponent);
  if (top == 309) {
    constexpr std::uint64_t past_largest = (std::uint64_t{1} << 54U) - 1U;
    return compare(value, dyadic_decimal(past_largest, 970)) < 0;
  }
  return compare(value, dyadic_decimal(1, -1075)) > 0;
}

struct compact_json_reader {
  std::string_view text{};
  std::size_t max_depth{};
  std::size_t position{};
  std::string output{};

  // NUL sentinel at end; unescaped NUL is invalid in JSON strings.
  [[nodiscard]] constexpr char peek() const noexcept {
    return position < text.size() ? text[position] : '\0';
  }

  constexpr void take() { output.push_back(text[position++]); }

  constexpr bool take_if(const char character) {
    if (peek() != character) {
      return false;
    }
    take();
    return true;
  }

  constexpr void skip_whitespace() noexcept {
    while (position < text.size()) {
      const char character = text[position];
      if (static_cast<unsigned char>(character) > 0x20U) {
        return;
      }
      if (character != ' ' && character != '\t' && character != '\n' &&
          character != '\r') {
        return;
      }
      ++position;
    }
  }

  constexpr bool advance_if(const char character) noexcept {
    if (peek() != character) {
      return false;
    }
    ++position;
    return true;
  }

  constexpr bool read_word(const std::string_view word) {
    if (!text.substr(position).starts_with(word)) {
      return false;
    }
    output.append(word);
    position += word.size();
    return true;
  }

  constexpr bool skip_digits() noexcept {
    if (!is_json_digit(peek())) {
      return false;
    }
    while (is_json_digit(peek())) {
      ++position;
    }
    return true;
  }

  constexpr bool read_number() {
    const auto begin = position;
    advance_if('-');
    // Leading zero must stand alone.
    if (!advance_if('0') && !skip_digits()) {
      return false;
    }
    if (advance_if('.') && !skip_digits()) {
      return false;
    }
    if (advance_if('e') || advance_if('E')) {
      if (!advance_if('+')) {
        advance_if('-');
      }
      if (!skip_digits()) {
        return false;
      }
    }
    const auto token = text.substr(begin, position - begin);
    if (!rounds_to_finite_double(token)) {
      return false;
    }
    output.append(token);
    return true;
  }

  constexpr bool skip_code_unit(unsigned& unit) noexcept {
    unit = 0;
    for (int digit = 0; digit < 4; ++digit) {
      const char character = peek();
      if (is_json_digit(character)) {
        unit = (unit * 16U) + static_cast<unsigned>(character - '0');
      } else if (character >= 'a' && character <= 'f') {
        unit = (unit * 16U) + static_cast<unsigned>(character - 'a') + 10U;
      } else if (character >= 'A' && character <= 'F') {
        unit = (unit * 16U) + static_cast<unsigned>(character - 'A') + 10U;
      } else {
        return false;
      }
      ++position;
    }
    return true;
  }

  // Surrogate escapes require high (\uD800..\uDBFF) followed by low (\uDC00..\uDFFF).
  constexpr bool skip_escape() noexcept {
    if (!advance_if('u')) {
      constexpr std::string_view short_escapes = "\"\\/bfnrt";
      if (!short_escapes.contains(peek())) {
        return false;
      }
      ++position;
      return true;
    }
    unsigned unit{};
    if (!skip_code_unit(unit) || (unit >= 0xDC00U && unit <= 0xDFFFU)) {
      return false;
    }
    if (unit < 0xD800U || unit > 0xDBFFU) {
      return true;
    }
    unsigned low{};
    return advance_if('\\') && advance_if('u') && skip_code_unit(low) &&
           low >= 0xDC00U && low <= 0xDFFFU;
  }

  constexpr bool read_string() {
    const auto begin = position;
    if (!advance_if('"')) {
      return false;
    }
    while (true) {
      if !consteval {
        while (text.size() - position >= 8U) {
          std::uint64_t word = 0;
          std::memcpy(&word, text.data() + position, sizeof(word));
          constexpr std::uint64_t ones = 0x0101010101010101ULL;
          constexpr std::uint64_t highs = 0x8080808080808080ULL;
          const std::uint64_t below = (word - (ones * 0x20U)) & ~word & highs;
          const std::uint64_t qx = word ^ (ones * static_cast<unsigned char>('"'));
          const std::uint64_t bx = word ^ (ones * static_cast<unsigned char>('\\'));
          const std::uint64_t eq_q = (qx - ones) & ~qx & highs;
          const std::uint64_t eq_b = (bx - ones) & ~bx & highs;
          const std::uint64_t mask = below | eq_q | eq_b;
          if (mask == 0U) {
            position += 8U;
            continue;
          }
          if constexpr (std::endian::native == std::endian::little) {
            position += static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
          } else {
            position += static_cast<std::size_t>(std::countl_zero(mask)) >> 3U;
          }
          break;
        }
      }
      const char character = peek();
      if (static_cast<unsigned char>(character) < 0x20U) {
        return false;
      }
      ++position;
      if (character == '"') {
        output.append(text.substr(begin, position - begin));
        return true;
      }
      if (character == '\\' && !skip_escape()) {
        return false;
      }
    }
  }

  constexpr bool read_container(const char open, const std::size_t depth) {
    const char close = open == '[' ? ']' : '}';
    take();
    skip_whitespace();
    if (take_if(close)) {
      return true;
    }
    while (true) {
      if (open == '{') {
        skip_whitespace();
        if (!read_string()) {
          return false;
        }
        skip_whitespace();
        if (!take_if(':')) {
          return false;
        }
      }
      if (!read_value(depth)) {
        return false;
      }
      skip_whitespace();
      if (take_if(close)) {
        return true;
      }
      if (!take_if(',')) {
        return false;
      }
    }
  }

  constexpr bool read_value(const std::size_t depth) {
    skip_whitespace();
    switch (peek()) {
    case '{':
    case '[':
      return depth < max_depth && read_container(peek(), depth + 1);
    case '"':
      return read_string();
    case 't':
      return read_word("true");
    case 'f':
      return read_word("false");
    case 'n':
      return read_word("null");
    default:
      return read_number();
    }
  }
};

[[nodiscard]] constexpr std::optional<std::string>
compact_json(const std::string_view text, const std::size_t max_depth) {
  if (!is_utf8(text)) {
    return std::nullopt;
  }
  compact_json_reader reader{.text = text, .max_depth = max_depth};
  reader.skip_whitespace();
  if (reader.position == text.size()) {
    return std::nullopt;
  }
  reader.output.reserve(text.size() - reader.position);
  if (!reader.read_value(0)) {
    return std::nullopt;
  }
  reader.skip_whitespace();
  if (reader.position != text.size()) {
    return std::nullopt;
  }
  return std::move(reader.output);
}

} // namespace schemacpp::detail
