#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Constexpr canonical double formatting matching std::to_chars, and the number that
// stands for a float in JSON.
namespace schemacpp::detail {

constexpr std::string decimal(std::uint64_t value) {
  std::string digits{};
  do {
    digits.push_back(static_cast<char>('0' + (value % 10U)));
    value /= 10U;
  } while (value != 0U);
  std::ranges::reverse(digits);
  return digits;
}

// Non-negative `digits * 10^exponent`, no leading zero; zero has empty digits.
struct exact_decimal {
  std::string digits{};
  int exponent{};
};

using decimal_limbs = std::vector<std::uint32_t>;

inline constexpr std::uint32_t decimal_limb_base = 1'000'000'000U;

constexpr void multiply(decimal_limbs& number, const std::uint32_t factor) {
  // limb < 10^9 and factor < 2^32, so product + carry fits in uint64_t.
  std::uint64_t carry = 0;
  for (auto& limb : number) {
    const std::uint64_t product = (std::uint64_t{limb} * factor) + carry;
    limb = static_cast<std::uint32_t>(product % decimal_limb_base);
    carry = product / decimal_limb_base;
  }
  for (; carry != 0; carry /= decimal_limb_base) {
    number.push_back(static_cast<std::uint32_t>(carry % decimal_limb_base));
  }
}

// Exact mantissa * 2^exponent; negative exponents multiply by 5^|e| over 10^|e|.
constexpr exact_decimal dyadic_decimal(std::uint64_t mantissa, const int exponent) {
  if (mantissa == 0) {
    return {};
  }
  decimal_limbs number{};
  for (; mantissa != 0; mantissa /= decimal_limb_base) {
    number.push_back(static_cast<std::uint32_t>(mantissa % decimal_limb_base));
  }
  const bool fraction = exponent < 0;
  // 5^13 and 2^31 are the largest powers fitting in uint32_t.
  const int step = fraction ? 13 : 31;
  const std::uint32_t base = fraction ? 5U : 2U;
  for (int remaining = fraction ? -exponent : exponent; remaining > 0;
       remaining -= step) {
    std::uint32_t factor = 1;
    for (int power = 0; power < std::min(step, remaining); ++power) {
      factor *= base;
    }
    multiply(number, factor);
  }
  std::string digits = decimal(number.back());
  for (auto limb = number.rbegin() + 1; limb != number.rend(); ++limb) {
    const auto group = decimal(*limb);
    digits.append(9U - group.size(), '0');
    digits += group;
  }
  return exact_decimal{.digits = std::move(digits),
                       .exponent = fraction ? exponent : 0};
}

constexpr std::strong_ordering compare(const exact_decimal& left,
                                       const exact_decimal& right) {
  if (left.digits.empty() || right.digits.empty()) {
    return !left.digits.empty() <=> !right.digits.empty();
  }
  // Position past first digit orders magnitudes when there are no leading zeros.
  const auto left_top = std::ssize(left.digits) + left.exponent;
  const auto right_top = std::ssize(right.digits) + right.exponent;
  if (left_top != right_top) {
    return left_top <=> right_top;
  }
  const auto width = std::max(left.digits.size(), right.digits.size());
  for (std::size_t index = 0; index < width; ++index) {
    const char left_digit = index < left.digits.size() ? left.digits[index] : '0';
    const char right_digit = index < right.digits.size() ? right.digits[index] : '0';
    if (left_digit != right_digit) {
      return left_digit <=> right_digit;
    }
  }
  return std::strong_ordering::equal;
}

constexpr exact_decimal rounded(const exact_decimal& value, const std::size_t count,
                                const bool up) {
  exact_decimal result{
      .digits = value.digits.substr(0, count),
      .exponent = value.exponent + static_cast<int>(value.digits.size() - count),
  };
  if (up) {
    auto digit = result.digits.rbegin();
    for (; digit != result.digits.rend() && *digit == '9'; ++digit) {
      *digit = '0';
    }
    if (digit == result.digits.rend()) {
      result.digits.insert(result.digits.begin(), '1');
    } else {
      ++*digit;
    }
  }
  return result;
}

constexpr std::strong_ordering remainder_against_half(const exact_decimal& value,
                                                      const std::size_t count) {
  const auto rest = std::string_view{value.digits}.substr(count);
  if (rest.front() != '5') {
    return rest.front() <=> '5';
  }
  return rest.find_first_not_of('0', 1) == std::string_view::npos
             ? std::strong_ordering::equal
             : std::strong_ordering::greater;
}

// Open interval between neighbor midpoints; closed when tie-to-even rounds to it.
struct round_trip_interval {
  exact_decimal lower{};
  exact_decimal upper{};
  bool closed{};

  [[nodiscard]] constexpr bool contains(const exact_decimal& value) const {
    const auto above = compare(value, lower);
    const auto below = compare(value, upper);
    return closed ? above >= 0 && below <= 0 : above > 0 && below < 0;
  }
};

struct binary_value {
  std::uint64_t mantissa{};
  int exponent{};
  // True at powers of 2 above smallest normal, where lower neighbor is half as far.
  bool narrow_below{};
};

template <std::floating_point Float>
constexpr binary_value binary_value_of(const Float magnitude) {
  using limits = std::numeric_limits<Float>;
  using bits_type =
      std::conditional_t<std::same_as<Float, float>, std::uint32_t, std::uint64_t>;
  constexpr int fraction_bits = limits::digits - 1;
  constexpr std::uint64_t leading_bit = std::uint64_t{1} << fraction_bits;
  const std::uint64_t bits = std::bit_cast<bits_type>(magnitude);
  const std::uint64_t fraction = bits & (leading_bit - 1U);
  const auto biased = static_cast<int>(bits >> fraction_bits);
  return binary_value{
      .mantissa = biased == 0 ? fraction : fraction | leading_bit,
      .exponent = std::max(biased, 1) - (limits::max_exponent - 1 + fraction_bits),
      .narrow_below = fraction == 0 && biased > 1,
  };
}

template <std::floating_point Float>
constexpr exact_decimal exact_decimal_of(const Float magnitude) {
  const auto binary = binary_value_of(magnitude);
  return dyadic_decimal(binary.mantissa, binary.exponent);
}

// The decimals that read back as `magnitude`.
template <std::floating_point Float>
constexpr round_trip_interval round_trip_interval_of(const Float magnitude) {
  const auto [mantissa, exponent, narrow_below] = binary_value_of(magnitude);
  return round_trip_interval{
      .lower = narrow_below ? dyadic_decimal((4U * mantissa) - 1U, exponent - 2)
                            : dyadic_decimal((2U * mantissa) - 1U, exponent - 1),
      .upper = dyadic_decimal((2U * mantissa) + 1U, exponent - 1),
      .closed = mantissa % 2U == 0U,
  };
}

// Shortest round-trip decimal (nearest, tie to even), matching std::to_chars.
template <std::floating_point Float>
constexpr exact_decimal shortest_decimal(const Float magnitude) {
  const auto interval = round_trip_interval_of(magnitude);
  const auto value = exact_decimal_of(magnitude);
  // Only the two `count`-digit decimals bracketing `value` can be nearest.
  for (std::size_t count = 1; count < value.digits.size(); ++count) {
    const auto down = rounded(value, count, false);
    const auto up = rounded(value, count, true);
    const bool down_fits = interval.contains(down);
    const bool up_fits = interval.contains(up);
    if (down_fits && up_fits) {
      const auto half = remainder_against_half(value, count);
      const bool even = (down.digits.back() - '0') % 2 == 0;
      return half < 0 || (half == 0 && even) ? down : up;
    }
    if (down_fits || up_fits) {
      return down_fits ? down : up;
    }
  }
  return value;
}

constexpr void drop_trailing_zeros(exact_decimal& value) {
  for (; value.digits.back() == '0'; ++value.exponent) {
    value.digits.pop_back();
  }
}

// The double that a float's shortest digits read as: an estimate, which is exact but
// for the largest and smallest floats, moved until `value` reads back as it.
constexpr double nearest_double(const exact_decimal& value) {
  double digits = 0.0;
  for (const char digit : value.digits) {
    digits = (digits * 10.0) + (digit - '0');
  }
  double scale = 1.0;
  for (int power = std::abs(value.exponent); power > 0; --power) {
    scale *= 10.0;
  }
  double number = value.exponent < 0 ? digits / scale : digits * scale;
  for (auto interval = round_trip_interval_of(number); !interval.contains(value);
       interval = round_trip_interval_of(number)) {
    const auto bits = std::bit_cast<std::uint64_t>(number);
    const bool above = compare(value, interval.upper) >= 0;
    number = std::bit_cast<double>(above ? bits + 1U : bits - 1U);
  }
  return number;
}

// Whether std::to_chars writes a whole number in full rather than as its shortest
// digits with an exponent. The standard asks for the shorter text, and for the first
// one if they are as long.
constexpr bool is_written_in_full(const exact_decimal& shortest) {
  return shortest.exponent >= 0 &&
         shortest.exponent <= (shortest.digits.size() == 1 ? 4 : 5);
}

// std::from_chars is not constexpr, so this works out what it would read.
constexpr double written_number_constant(const float value) {
  if (value < 0.0F) {
    return -written_number_constant(-value);
  }
  auto shortest = shortest_decimal(value);
  drop_trailing_zeros(shortest);
  if (is_written_in_full(shortest)) {
    return value;
  }
  return nearest_double(shortest);
}

// The number a `value` is in JSON: what std::to_chars writes for it, read back. It is
// seldom `value` itself (0.1f is written 0.1), so a float is checked, and its bounds
// are published, as this number. It converts back to `value`, and it orders floats as
// they are ordered.
constexpr double written_number(const float value) {
  if (!std::isfinite(value) || value == 0.0F) {
    return value;
  }
  if consteval {
    return written_number_constant(value);
  }
  std::array<char, 32> text{};
  const auto written = std::to_chars(text.data(), text.data() + text.size(), value);
  double number{};
  std::from_chars(text.data(), written.ptr, number);
  return number;
}

// Canonical double format (positional for exp -4..15, else `1.5E300`/`1E-5`; keeps -0).
constexpr void append_canonical_double(std::string& output, const double value) {
  constexpr std::uint64_t sign_bit = std::uint64_t{1} << 63U;
  const auto bits = std::bit_cast<std::uint64_t>(value);
  if ((bits & sign_bit) != 0U) {
    output.push_back('-');
  }
  if ((bits & ~sign_bit) == 0U) {
    output.push_back('0');
    return;
  }
  auto shortest = shortest_decimal(std::bit_cast<double>(bits & ~sign_bit));
  drop_trailing_zeros(shortest);
  const std::string_view digits = shortest.digits;
  const auto count = std::ssize(digits);
  const auto leading = shortest.exponent + count - 1;
  if (leading < -4 || leading > 15) {
    output.push_back(digits.front());
    if (count > 1) {
      output.push_back('.');
      output.append(digits.substr(1));
    }
    output.append(leading < 0 ? "E-" : "E");
    output.append(
        decimal(static_cast<std::uint64_t>(leading < 0 ? -leading : leading)));
  } else if (leading < 0) {
    output.append("0.");
    output.append(static_cast<std::size_t>(-leading - 1), '0');
    output.append(digits);
  } else if (count <= leading + 1) {
    output.append(digits);
    output.append(static_cast<std::size_t>(leading + 1 - count), '0');
  } else {
    const auto whole = static_cast<std::size_t>(leading + 1);
    output.append(digits.substr(0, whole));
    output.push_back('.');
    output.append(digits.substr(whole));
  }
}

} // namespace schemacpp::detail
