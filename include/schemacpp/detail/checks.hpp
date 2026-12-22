#pragma once

#include <algorithm>
#include <cmath>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <meta>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_compact.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <string_view>
#include <utility>

// Member checks shared by decode and typed validation. Only the decoder reads
// or coerces input. It supplies the parsed number as well as the converted
// value so an inexact conversion cannot make a constraint appear to pass.
namespace schemacpp::detail {

[[nodiscard]] constexpr std::size_t code_points(const std::string_view text) noexcept {
  return static_cast<std::size_t>(std::ranges::count_if(text, [](const char byte) {
    return (static_cast<unsigned char>(byte) & 0xC0U) != 0x80U;
  }));
}

// Exact comparison without rounding `integer` to double.
template <std::integral Integer>
[[nodiscard]] constexpr std::partial_ordering
compare_exactly(const Integer integer, const double number) noexcept {
  // Exact truncation bounds: signed in [-2^63, 2^63), unsigned in [0, 2^64).
  constexpr double past = std::signed_integral<Integer> ? 0x1p63 : 0x1p64;
  constexpr double lowest = std::signed_integral<Integer> ? -0x1p63 : 0.0;
  if (number >= past) {
    return std::partial_ordering::less;
  }
  if (number < lowest) {
    return std::partial_ordering::greater;
  }
  const auto whole = static_cast<Integer>(number);
  if (integer != whole) {
    return integer <=> whole;
  }
  return 0.0 <=> number - static_cast<double>(whole);
}

[[nodiscard]] inline std::partial_ordering compare_parsed(const json_node view,
                                                          const double bound) noexcept {
  if (const auto integer = view.signed_integer()) {
    return compare_exactly(*integer, bound);
  }
  if (const auto integer = view.unsigned_integer()) {
    return compare_exactly(*integer, bound);
  }
  return *view.number() <=> bound;
}

[[nodiscard]] constexpr bool within(const std::partial_ordering order,
                                    const checked_end& end) noexcept {
  if (end.lower) {
    return end.exclusive ? order > 0 : order >= 0;
  }
  return end.exclusive ? order < 0 : order <= 0;
}

// Tag passed in place of json_node when validate() checks program-built values.
struct no_json {};

// Floats from json_node check parsed value (schema parity) then converted value
// (rounding); `[[maybe_unused]]` Source splits decode/validate specializations. A
// `float` and its limit compare as the numbers they are written as do.
template <typename Number, typename Source>
[[nodiscard]] constexpr bool
meets_end(const Number value, const Number limit, const checked_end& end,
          [[maybe_unused]] const Source view, const auto& here) {
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if (!within(compare_parsed(view, end.value.floating), end)) {
      here.report(IssueKind::violated_constraint, end.reason);
      return false;
    }
    if (end.exclusive && !within(value <=> limit, end)) {
      here.report(IssueKind::violated_constraint, end.rounded_reason);
      return false;
    }
  } else if (!within(value <=> limit, end)) {
    here.report(IssueKind::violated_constraint, end.reason);
    return false;
  }
  return true;
}

template <std::meta::info Constraint, typename Number, typename Source>
[[nodiscard]] constexpr bool meets_range(const Number value, const Source view,
                                         const auto& here) {
  constexpr checked_range limits = checked_range_of(Constraint, ^^Number);
  if constexpr (limits.lower.present) {
    if (!meets_end(value, bound_value<Number>(limits.lower.value), limits.lower, view,
                   here)) {
      return false;
    }
  }
  if constexpr (limits.upper.present) {
    return meets_end(value, bound_value<Number>(limits.upper.value), limits.upper, view,
                     here);
  }
  return true;
}

[[nodiscard]] constexpr bool is_multiple(std::uint64_t magnitude,
                                         const checked_multiple& multiple) noexcept {
  if (multiple.two_exponent > 0) {
    if (multiple.two_exponent >= 64) {
      return magnitude == 0U;
    }
    const std::uint64_t power = std::uint64_t{1} << multiple.two_exponent;
    if (magnitude % power != 0U) {
      return false;
    }
    magnitude /= power;
  }
  return magnitude % multiple.odd == 0U;
}

// In whole numbers, because a double cannot hold every decimal: 2.9E22 is no multiple
// of 3, and the double nearest to it is one. The factor is odd * 2^two_exponent, and 10
// is 5 * 2, so both sides are compared by their fives and by their twos.
[[nodiscard]] constexpr bool is_multiple(exact_decimal number,
                                         const checked_multiple& multiple) {
  if (number.digits.empty()) {
    return true;
  }
  drop_trailing_zeros(number);
  // The digits do not end in 0 now. If they need a factor of 5, they are odd.
  const int twos = multiple.two_exponent - number.exponent;
  if (twos >= 64 || (twos > 0 && number.exponent < 0)) {
    return false;
  }
  // This stays below 10^17: a factor is exactly its shortest decimal.
  std::uint64_t divisor = multiple.odd;
  for (int power = number.exponent; power < 0; ++power) {
    divisor *= 5U;
  }
  std::uint64_t remainder = 0;
  std::uint64_t low_bits = 0;
  for (const char digit : number.digits) {
    const auto unit = static_cast<std::uint64_t>(digit - '0');
    remainder = ((remainder * 10U) + unit) % divisor;
    low_bits = (low_bits * 10U) + unit;
  }
  for (int power = number.exponent; power > 0; --power) {
    remainder = (remainder * 5U) % divisor;
  }
  return remainder == 0U && (twos <= 0 || low_bits % (std::uint64_t{1} << twos) == 0U);
}

[[nodiscard]] inline bool is_parsed_multiple(const json_node view,
                                             const checked_multiple& multiple) {
  if (const auto integer = view.signed_integer()) {
    // Signed values here are negative; parser stores non-negative as unsigned.
    return is_multiple(std::uint64_t{0} - static_cast<std::uint64_t>(*integer),
                       multiple);
  }
  if (const auto integer = view.unsigned_integer()) {
    return is_multiple(*integer, multiple);
  }
  return is_multiple(decimal_of(view.source()), multiple);
}

// A value is a multiple if the decimal written for it is one. From 2^53 up a double can
// have two: encode writes in full only what is an integer of 64 bits, and
// encode_verbatim writes larger ones in full too. A checked value must do for both.
template <std::floating_point Number>
[[nodiscard]] constexpr bool is_floating_multiple(const Number value,
                                                  const checked_multiple& multiple) {
  if (!std::isfinite(value)) {
    return false;
  }
  double number = value;
  if constexpr (std::same_as<Number, float>) {
    number = written_number(value);
  }
  const double magnitude = number < 0.0 ? -number : number;
  if (magnitude < 0x1p53) {
    const auto whole = static_cast<std::uint64_t>(magnitude);
    if (static_cast<double>(whole) == magnitude) {
      return is_multiple(whole, multiple);
    }
  }
  auto shortest = shortest_digits(magnitude);
  drop_trailing_zeros(shortest);
  if (is_written_in_full(shortest)) {
    const bool is_integer = number >= -0x1p63 && number < 0x1p64;
    if (!is_multiple(exact_decimal_of(magnitude), multiple)) {
      return false;
    }
    if (is_integer) {
      return true;
    }
  }
  return is_multiple(std::move(shortest), multiple);
}

// Floats from json_node check parsed then converted; `[[maybe_unused]]` Source splits
// decode/validate specializations (see meets_size).
template <std::meta::info Constraint, typename Number, typename Source>
[[nodiscard]] constexpr bool meets_multiple(const Number value,
                                            [[maybe_unused]] const Source view,
                                            const auto& here) {
  constexpr checked_multiple multiple = checked_multiple_of(Constraint, ^^Number);
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if (!is_parsed_multiple(view, multiple)) {
      here.report(IssueKind::violated_constraint, multiple.reason);
      return false;
    }
    if (!is_floating_multiple(value, multiple)) {
      here.report(IssueKind::violated_constraint, multiple.rounded_reason);
      return false;
    }
  } else if constexpr (std::floating_point<Number>) {
    if (!is_floating_multiple(value, multiple)) {
      here.report(IssueKind::violated_constraint, multiple.reason);
      return false;
    }
  } else if (value % bound_value<Number>(multiple.value) != 0) {
    here.report(IssueKind::violated_constraint, multiple.reason);
    return false;
  }
  return true;
}

// `Source` splits decode() vs validate() into distinct specializations: GCC 16 emits
// duplicate symbols if one annotation-keyed specialization is reached from two
// non-inlined instantiations.
template <std::meta::info Constraint, typename Source>
[[nodiscard]] constexpr bool meets_size(const std::size_t size, const auto& here) {
  constexpr checked_size limits = checked_size_of(Constraint);
  if constexpr (limits.min != 0U) {
    if (size < limits.min) {
      here.report(IssueKind::violated_constraint, limits.min_reason);
      return false;
    }
  }
  if constexpr (limits.max != std::numeric_limits<std::size_t>::max()) {
    if (size > limits.max) {
      here.report(IssueKind::violated_constraint, limits.max_reason);
      return false;
    }
  }
  return true;
}

template <std::meta::info Constraint, typename Value, typename Source>
[[nodiscard]] constexpr bool meets(const Value& value, const Source view,
                                   const auto& here) {
  if constexpr (annotation_matches(Constraint, ^^range)) {
    return meets_range<Constraint>(value, view, here);
  } else if constexpr (annotation_matches(Constraint, ^^multiple_of)) {
    return meets_multiple<Constraint>(value, view, here);
  } else if constexpr (annotation_matches(Constraint, ^^length)) {
    return meets_size<Constraint, Source>(code_points(value), here);
  } else {
    return meets_size<Constraint, Source>(value.size(), here);
  }
}

template <std::meta::info Validator, typename Value>
[[nodiscard]] Status call_member_validator(const Value& value) {
  if constexpr (std::meta::is_static_member(Validator)) {
    return [:Validator:](value);
  } else {
    return value.[:Validator:]();
  }
}

// Runs `check<&fn>` annotations then `[[= validator]]` member functions in declaration
// order, stopping at the first failure.
template <std::meta::info Entity, typename Value>
[[nodiscard]] bool passes_checks(const Value& value, const decode_cursor& here) {
  template for (constexpr std::meta::info validator : validators_v<Entity>) {
    if (const Status status = [:validator:](value); !status) {
      here.reject(status.error());
      return false;
    }
  }
  if constexpr (std::meta::is_type(Entity)) {
    template for (constexpr std::meta::info fn : member_validators_v<Entity>) {
      if (const Status status = call_member_validator<fn>(value); !status) {
        here.reject(status.error());
        return false;
      }
    }
  }
  return true;
}

template <std::meta::info Member, typename Value, typename Source>
[[nodiscard]] bool accepts_member(const Value& value, const Source view,
                                  const decode_cursor& here) {
  if constexpr (kind_of(^^Value) == value_kind::optional) {
    return !value.has_value() || accepts_member<Member>(*value, view, here);
  } else if constexpr (kind_of(^^Value) == value_kind::indirect) {
    if constexpr (!std::same_as<Source, json_node>) {
      if (value.valueless_after_move()) {
        return true;
      }
    }
    return accepts_member<Member>(*value, view, here);
  } else {
    bool met = true;
    template for (constexpr std::meta::info constraint :
                  checked_constraints_v<Member>) {
      if (!meets<constraint>(value, view, here)) {
        met = false;
      }
    }
    return met && passes_checks<Member>(value, here);
  }
}

} // namespace schemacpp::detail
