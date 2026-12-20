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
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <string_view>

// Member checks shared by decode and typed validation. Only the decoder reads
// or coerces input. It supplies the parsed number as well as the converted
// value so an inexact conversion cannot make a constraint appear to pass.
namespace schemacpp::detail {

[[nodiscard]] constexpr std::size_t code_points(const std::string_view text) noexcept {
  std::size_t count = 0;
  for (const char byte : text) {
    // UTF-8 continuation bytes 0x80..0xBF are signed [-128, -65];
    // all leading/ASCII bytes are >= -64 (auto-vectorizes to pcmpgtb).
    count += static_cast<std::size_t>(static_cast<signed char>(byte) >= -64);
  }
  return count;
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

template <bool Lower, bool Exclusive>
[[nodiscard]] constexpr bool within_order(const std::partial_ordering order) noexcept {
  if constexpr (Lower) {
    return Exclusive ? order > 0 : order >= 0;
  } else {
    return Exclusive ? order < 0 : order <= 0;
  }
}

template <bool Lower, bool Exclusive, typename Number>
[[nodiscard]] constexpr bool within_value(const Number value,
                                          const Number limit) noexcept {
  if constexpr (Lower) {
    return Exclusive ? value > limit : value >= limit;
  } else {
    return Exclusive ? value < limit : value <= limit;
  }
}

// Tag passed in place of json_node when validate() checks program-built values.
struct no_json {};

template <bool Lower, bool Exclusive, typename Float>
[[gnu::noinline]] [[nodiscard]] bool
meets_end_parsed(const Float value, const Float limit, const checked_end& end,
                 const json_node view, const decode_cursor& here) {
  if (!within_order<Lower, Exclusive>(
          compare_parsed(view, static_cast<double>(limit)))) {
    here.report(IssueKind::violated_constraint, end.reason);
    return false;
  }
  if constexpr (Exclusive) {
    if (!within_value<Lower, Exclusive>(value, limit)) {
      here.report(IssueKind::violated_constraint, end.rounded_reason);
      return false;
    }
  }
  return true;
}

// Floats from json_node check parsed value (schema parity) then converted value
// (rounding); `[[maybe_unused]]` Source splits decode/validate specializations.
template <bool Lower, bool Exclusive, typename Number, typename Source>
[[nodiscard]] constexpr bool
meets_end(const Number value, const Number limit, const checked_end& end,
          [[maybe_unused]] const Source view, const auto& here) {
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if constexpr (std::same_as<Number, double>) {
      if (view.kind() == JsonKind::number) [[likely]] {
        if (!within_value<Lower, Exclusive>(value, limit)) [[unlikely]] {
          here.report(IssueKind::violated_constraint, end.reason);
          return false;
        }
        return true;
      }
    }
    return meets_end_parsed<Lower, Exclusive>(value, limit, end, view, here);
  } else {
    if (!within_value<Lower, Exclusive>(value, limit)) [[unlikely]] {
      here.report(IssueKind::violated_constraint, end.reason);
      return false;
    }
    return true;
  }
}

template <std::meta::info Constraint, typename Number, typename Source>
[[nodiscard]] constexpr bool meets_range(const Number value, const Source view,
                                         const auto& here) {
  static constexpr checked_range limits = checked_range_of(Constraint, ^^Number);
  if constexpr (limits.lower.present) {
    if (!meets_end<true, limits.lower.exclusive>(
            value, bound_value<Number>(limits.lower.value), limits.lower, view, here)) {
      return false;
    }
  }
  if constexpr (limits.upper.present) {
    return meets_end<false, limits.upper.exclusive>(
        value, bound_value<Number>(limits.upper.value), limits.upper, view, here);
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

[[nodiscard]] inline bool is_parsed_multiple(const json_node view,
                                             const checked_multiple& multiple,
                                             const double factor) noexcept {
  if (const auto integer = view.signed_integer()) {
    // Signed values here are negative; parser stores non-negative as unsigned.
    return is_multiple(std::uint64_t{0} - static_cast<std::uint64_t>(*integer),
                       multiple);
  }
  if (const auto integer = view.unsigned_integer()) {
    return is_multiple(*integer, multiple);
  }
  return std::fmod(*view.number(), factor) == 0.0;
}

template <typename Float>
[[gnu::noinline]] [[nodiscard]] bool
meets_multiple_parsed(const Float value, const Float factor,
                      const checked_multiple& multiple, const json_node view,
                      const decode_cursor& here) {
  if (!is_parsed_multiple(view, multiple, static_cast<double>(factor))) {
    here.report(IssueKind::violated_constraint, multiple.reason);
    return false;
  }
  if (std::fmod(value, factor) != Float{0}) {
    here.report(IssueKind::violated_constraint, multiple.rounded_reason);
    return false;
  }
  return true;
}

// Floats from json_node check parsed then converted; `[[maybe_unused]]` Source splits
// decode/validate specializations (see meets_size).
template <std::meta::info Constraint, typename Number, typename Source>
[[nodiscard]] constexpr bool meets_multiple(const Number value,
                                            [[maybe_unused]] const Source view,
                                            const auto& here) {
  static constexpr checked_multiple multiple =
      checked_multiple_of(Constraint, ^^Number);
  constexpr auto factor = bound_value<Number>(multiple.value);
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if constexpr (std::same_as<Number, double>) {
      if (view.kind() == JsonKind::number) [[likely]] {
        if (std::fmod(value, factor) != 0.0) [[unlikely]] {
          here.report(IssueKind::violated_constraint, multiple.reason);
          return false;
        }
        return true;
      }
    }
    return meets_multiple_parsed(value, factor, multiple, view, here);
  } else if constexpr (std::floating_point<Number>) {
    if (std::fmod(value, factor) != Number{0}) [[unlikely]] {
      here.report(IssueKind::violated_constraint, multiple.reason);
      return false;
    }
  } else if (value % factor != 0) [[unlikely]] {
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

template <std::meta::info Constraint, typename Source>
[[nodiscard]] constexpr bool meets_length(const std::string_view value,
                                          const auto& here) {
  constexpr checked_size limits = checked_size_of(Constraint);
  const std::size_t bytes = value.size();
  if constexpr (limits.min != 0U) {
    if (bytes < limits.min) {
      here.report(IssueKind::violated_constraint, limits.min_reason);
      return false;
    }
  }
  constexpr bool max_unbounded = limits.max == std::numeric_limits<std::size_t>::max();
  if (max_unbounded || bytes <= limits.max) {
    if constexpr (limits.min == 0U) {
      return true;
    } else if constexpr (limits.min == 1U) {
      if (std::same_as<Source, json_node> ||
          static_cast<signed char>(value[0]) >= -64) {
        return true;
      }
    } else if constexpr (std::same_as<Source, json_node> &&
                         limits.min <= std::numeric_limits<std::size_t>::max() / 4U) {
      if (bytes >= limits.min * 4U) {
        return true;
      }
    }
  }
  return meets_size<Constraint, Source>(code_points(value), here);
}

template <std::meta::info Constraint, typename Value, typename Source>
[[nodiscard]] constexpr bool meets(const Value& value, const Source view,
                                   const auto& here) {
  if constexpr (annotation_matches(Constraint, ^^range)) {
    return meets_range<Constraint>(value, view, here);
  } else if constexpr (annotation_matches(Constraint, ^^multiple_of)) {
    return meets_multiple<Constraint>(value, view, here);
  } else if constexpr (annotation_matches(Constraint, ^^length)) {
    return meets_length<Constraint, Source>(value, here);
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
