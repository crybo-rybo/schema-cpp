#include "json/core.hpp" // IWYU pragma: keep

#include "json/number.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace scrydantic::detail::json {
namespace {

// Positional exponent bounds; outside this range use scientific form.
constexpr int min_positional_exponent = -4;
constexpr int max_positional_exponent = 15;

// Fixed buffer for worst-case double spelling (32 chars).
class Spelling {
public:
  void push(const char character) noexcept { text_[size_++] = character; }

  void push(const std::string_view characters) noexcept {
    for (const char character : characters) {
      push(character);
    }
  }

  void zeros(std::size_t count) noexcept {
    for (; count > 0; --count) {
      push('0');
    }
  }

  void append_to(std::string& output) const { output.append(text_.data(), size_); }

private:
  std::array<char, 32> text_{};
  std::size_t size_{};
};

struct ShortestDecimal {
  std::array<char, 17> digit_storage{};
  std::size_t count{};
  int exponent{};

  [[nodiscard]] std::string_view digits() const noexcept {
    return {digit_storage.data(), count};
  }
};

// Extracts digits and exponent from std::to_chars scientific output.
[[nodiscard]] ShortestDecimal shortest_decimal(const double magnitude) noexcept {
  std::array<char, 32> buffer{};
  const auto written = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                     magnitude, std::chars_format::scientific);
  ShortestDecimal decimal{};
  const char* cursor = buffer.data();
  for (; *cursor != 'e'; ++cursor) {
    if (*cursor != '.') {
      decimal.digit_storage[decimal.count++] = *cursor;
    }
  }
  const bool negative = cursor[1] == '-';
  for (cursor += 2; cursor != written.ptr; ++cursor) {
    decimal.exponent = (decimal.exponent * 10) + (*cursor - '0');
  }
  if (negative) {
    decimal.exponent = -decimal.exponent;
  }
  return decimal;
}

void spell_positional(Spelling& spelling, const ShortestDecimal& decimal) noexcept {
  const auto digits = decimal.digits();
  if (decimal.exponent < 0) {
    spelling.push("0.");
    spelling.zeros(static_cast<std::size_t>(-decimal.exponent - 1));
    spelling.push(digits);
    return;
  }
  const auto whole = static_cast<std::size_t>(decimal.exponent) + 1U;
  if (digits.size() <= whole) {
    spelling.push(digits);
    spelling.zeros(whole - digits.size());
    return;
  }
  spelling.push(digits.substr(0, whole));
  spelling.push('.');
  spelling.push(digits.substr(whole));
}

void spell_scientific(Spelling& spelling, const ShortestDecimal& decimal) noexcept {
  const auto digits = decimal.digits();
  spelling.push(digits.front());
  if (digits.size() > 1) {
    spelling.push('.');
    spelling.push(digits.substr(1));
  }
  spelling.push('E');
  if (decimal.exponent < 0) {
    spelling.push('-');
  }
  const auto magnitude = decimal.exponent < 0 ? -decimal.exponent : decimal.exponent;
  std::array<char, 4> buffer{};
  const auto written =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), magnitude);
  spelling.push(std::string_view{buffer.data(), written.ptr});
}

} // namespace

std::optional<double> parse_double(const char* first, const char* last) noexcept {
  double value{};
  const auto [ptr, error] =
      std::from_chars(first, last, value, std::chars_format::general);
  if (error != std::errc{} || ptr != last) {
    return std::nullopt;
  }
  return value;
}

void append_double(std::string& output, const double value) {
  // Whole doubles in (-2^53, 2^53) format directly via to_chars without respelling.
  constexpr double max_exact_whole = 9007199254740992.0;
  if (value != 0.0 && value > -max_exact_whole && value < max_exact_whole) {
    const auto integer = static_cast<std::int64_t>(value);
    if (static_cast<double>(integer) == value) {
      std::array<char, 24> whole{};
      const auto end =
          std::to_chars(whole.data(), whole.data() + whole.size(), integer);
      output.append(whole.data(), end.ptr);
      return;
    }
  }
  Spelling spelling{};
  if (std::signbit(value)) {
    spelling.push('-');
  }
  if (value == 0.0) {
    spelling.push('0');
  } else {
    const auto decimal = shortest_decimal(std::fabs(value));
    if (decimal.exponent >= min_positional_exponent &&
        decimal.exponent <= max_positional_exponent) {
      spell_positional(spelling, decimal);
    } else {
      spell_scientific(spelling, decimal);
    }
  }
  spelling.append_to(output);
}

} // namespace scrydantic::detail::json
