#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_utf.hpp>
#include <string>
#include <string_view>

// A constexpr check that matches JsonView::parse() in grammar, UTF-8 and depth, and
// the removal of whitespace from text that has passed one.
namespace schemacpp::detail {

// The index of the quote that closes the string opened at `index` in valid JSON: the
// first one that an even number of backslashes precedes.
[[nodiscard]] constexpr std::size_t closing_quote(const std::string_view text,
                                                  std::size_t index) noexcept {
  std::size_t escapes = 0;
  do {
    // Not text.find(): under -fsanitize=undefined, GCC refuses its test for null in a
    // constant expression.
    const auto quote = std::ranges::find(
        text.begin() + static_cast<std::ptrdiff_t>(index) + 1, text.end(), '"');
    index = static_cast<std::size_t>(quote - text.begin());
    for (escapes = 0; text[index - 1 - escapes] == '\\';) {
      ++escapes;
    }
  } while (escapes % 2 != 0);
  return index;
}

// Appends valid JSON without the whitespace between its tokens. `text` must not view
// `output`.
constexpr void append_compact(std::string& output, const std::string_view text) {
  std::size_t kept = 0;
  for (std::size_t index = 0; index < text.size(); ++index) {
    const char character = text[index];
    if (character == '"') {
      index = closing_quote(text, index);
    } else if (character == ' ' || character == '\t' || character == '\n' ||
               character == '\r') {
      output.append(text.substr(kept, index - kept));
      kept = index + 1;
    }
  }
  output.append(text.substr(kept));
}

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

// The size of a JSON number that is within the range of double, without its sign.
[[nodiscard]] constexpr exact_decimal decimal_of(const std::string_view spelling) {
  const auto split = std::min(spelling.find_first_of("eE"), spelling.size());
  auto value = significand_of(spelling.substr(0, split));
  if (value.digits.empty()) { // Zero may have any exponent.
    return {};
  }
  if (split < spelling.size()) {
    value.exponent += static_cast<int>(exponent_of(spelling.substr(split + 1)));
  }
  return value;
}

// shortest_decimal of a positive `value`, by the faster std::to_chars at run time.
[[nodiscard]] constexpr exact_decimal shortest_digits(const double value) {
  if consteval {
    return shortest_decimal(value);
  }
  std::array<char, 32> text{};
  const auto written = std::to_chars(text.data(), text.data() + text.size(), value,
                                     std::chars_format::scientific);
  return decimal_of({text.data(), written.ptr});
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

struct json_reader {
  std::string_view text{};
  std::size_t max_depth{};
  std::size_t position{};

  // NUL sentinel at end; unescaped NUL is invalid in JSON strings.
  [[nodiscard]] constexpr char peek() const noexcept {
    return position < text.size() ? text[position] : '\0';
  }

  constexpr bool take_if(const char character) noexcept {
    if (peek() != character) {
      return false;
    }
    ++position;
    return true;
  }

  constexpr void skip_whitespace() noexcept {
    while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') {
      ++position;
    }
  }

  constexpr bool read_word(const std::string_view word) {
    if (!text.substr(position).starts_with(word)) {
      return false;
    }
    position += word.size();
    return true;
  }

  constexpr bool read_digits() {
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
    take_if('-');
    // Leading zero must stand alone.
    if (!take_if('0') && !read_digits()) {
      return false;
    }
    if (take_if('.') && !read_digits()) {
      return false;
    }
    if (take_if('e') || take_if('E')) {
      if (!take_if('+')) {
        take_if('-');
      }
      if (!read_digits()) {
        return false;
      }
    }
    return rounds_to_finite_double(text.substr(begin, position - begin));
  }

  constexpr bool read_code_unit(unsigned& unit) {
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
  constexpr bool read_escape() {
    if (!take_if('u')) {
      constexpr std::string_view short_escapes = "\"\\/bfnrt";
      if (!short_escapes.contains(peek())) {
        return false;
      }
      ++position;
      return true;
    }
    unsigned unit{};
    if (!read_code_unit(unit) || (unit >= 0xDC00U && unit <= 0xDFFFU)) {
      return false;
    }
    if (unit < 0xD800U || unit > 0xDBFFU) {
      return true;
    }
    unsigned low{};
    return take_if('\\') && take_if('u') && read_code_unit(low) && low >= 0xDC00U &&
           low <= 0xDFFFU;
  }

  constexpr bool read_string() {
    if (!take_if('"')) {
      return false;
    }
    while (true) {
      const char character = peek();
      if (static_cast<unsigned char>(character) < 0x20U) {
        return false;
      }
      ++position;
      if (character == '"') {
        return true;
      }
      if (character == '\\' && !read_escape()) {
        return false;
      }
    }
  }

  constexpr bool read_container(const char open, const std::size_t depth) {
    const char close = open == '[' ? ']' : '}';
    ++position;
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
  json_reader reader{.text = text, .max_depth = max_depth};
  if (!is_utf8(text) || !reader.read_value(0)) {
    return std::nullopt;
  }
  reader.skip_whitespace();
  if (reader.position != text.size()) {
    return std::nullopt;
  }
  std::string output;
  output.reserve(text.size());
  append_compact(output, text);
  return output;
}

} // namespace schemacpp::detail
