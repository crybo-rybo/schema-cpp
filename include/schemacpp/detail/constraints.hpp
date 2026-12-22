#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <meta>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/annotation_rules.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Constexpr resolution of constraint and validator annotations for checks, schemas, and
// decoding.
namespace schemacpp::detail {

struct constraint_annotation {
  std::meta::info what{};
  std::string_view name{};
};

inline constexpr std::array constraint_annotations{
    constraint_annotation{.what = ^^range, .name = "schemacpp::range"},
    constraint_annotation{.what = ^^multiple_of, .name = "schemacpp::multiple_of"},
    constraint_annotation{.what = ^^length, .name = "schemacpp::length"},
    constraint_annotation{.what = ^^items, .name = "schemacpp::items"},
    constraint_annotation{.what = ^^properties, .name = "schemacpp::properties"},
    constraint_annotation{.what = ^^pattern, .name = "schemacpp::pattern"},
};

consteval std::string_view constraint_name(const std::meta::info annotation) {
  for (const auto& constraint : constraint_annotations) {
    if (annotation_matches(annotation, constraint.what)) {
      return constraint.name;
    }
  }
  return {};
}

consteval bool is_constraint(const std::meta::info annotation) {
  return !constraint_name(annotation).empty();
}

consteval std::pair<std::size_t, std::size_t>
size_limits(const std::meta::info annotation) {
  if (annotation_matches(annotation, ^^length)) {
    const auto size = std::meta::extract<length>(annotation);
    return {size.min, size.max};
  }
  if (annotation_matches(annotation, ^^properties)) {
    const auto size = std::meta::extract<properties>(annotation);
    return {size.min, size.max};
  }
  const auto size = std::meta::extract<items>(annotation);
  return {size.min, size.max};
}

// Sees through std::optional and std::indirect.
consteval std::meta::info constrained_type(const std::meta::info member) {
  const auto type = owned_type(value_type_of(member));
  return kind_of(type) == value_kind::optional ? owned_type(element_of(type)) : type;
}

// Pattern is schema-only.
consteval bool is_checked_constraint(const std::meta::info annotation) {
  return is_constraint(annotation) && !annotation_matches(annotation, ^^pattern);
}

// Checked constraints in declaration order.
consteval std::vector<std::meta::info>
checked_constraints_of(const std::meta::info member) {
  std::vector<std::meta::info> constraints{};
  for (const auto annotation : std::meta::annotations_of(member)) {
    if (is_checked_constraint(annotation)) {
      constraints.push_back(annotation);
    }
  }
  return constraints;
}

template <std::meta::info Member>
inline constexpr auto checked_constraints_v =
    std::define_static_array(checked_constraints_of(Member));

struct numeric_type {
  bool floating{};
  bool single{};
  std::uint64_t maximum{};
  std::uint64_t lowest_magnitude{};
};

consteval numeric_type numeric_type_of(const std::meta::info type) {
  if (kind_of(type) == value_kind::floating) {
    return {.floating = true, .single = plain_type(type) == (^^float)};
  }
  const bool is_signed = std::meta::is_signed_type(type);
  const auto magnitude_bits = (std::meta::size_of(type) * 8U) - (is_signed ? 1U : 0U);
  const auto maximum = magnitude_bits == 64U
                           ? std::numeric_limits<std::uint64_t>::max()
                           : (std::uint64_t{1} << magnitude_bits) - 1U;
  // Signed min magnitude is maximum + 1.
  return {.maximum = maximum, .lowest_magnitude = is_signed ? maximum + 1U : 0U};
}

consteval bool is_set(const bound value) { return value.form != bound_form::none; }

consteval bound integer_bound(const bool negative, const std::uint64_t magnitude) {
  bound value{};
  value.form = bound_form::integer;
  value.negative = negative && magnitude != 0U;
  value.magnitude = magnitude;
  return value;
}

consteval bound floating_bound(const double number) {
  bound value{};
  value.form = bound_form::floating;
  value.floating = number;
  return value;
}

// Inspects IEEE bits because Inf/NaN arithmetic is not a constant expression.
consteval bool is_finite(const double number) {
  constexpr std::uint64_t exponent = std::uint64_t{0x7FF} << 52U;
  return (std::bit_cast<std::uint64_t>(number) & exponent) != exponent;
}

consteval std::string bound_text(const bound value) {
  if (value.form == bound_form::integer) {
    return (value.negative ? "-" : "") + decimal(value.magnitude);
  }
  const double number = value.floating;
  if (number != number) {
    return "NaN";
  }
  if (!is_finite(number)) {
    return number < 0.0 ? "-infinity" : "infinity";
  }
  std::string text{};
  append_canonical_double(text, number);
  return text;
}

consteval std::expected<bound, std::string>
integer_in(bound value, const numeric_type type, const std::string& name) {
  if (value.form == bound_form::floating) {
    const double number = value.floating;
    const double magnitude = number < 0.0 ? -number : number;
    if (!is_finite(number)) {
      return std::unexpected("is not finite");
    }
    // >= 2^64 overflows every integer type; >= 2^53 doubles are exact integers.
    if (magnitude >= 0x1p64) {
      return std::unexpected("is outside the range of " + name);
    }
    const auto whole = static_cast<std::uint64_t>(magnitude);
    if (static_cast<double>(whole) != magnitude) {
      return std::unexpected("is not an integer");
    }
    value = integer_bound(number < 0.0, whole);
  }
  if (value.magnitude > (value.negative ? type.lowest_magnitude : type.maximum)) {
    return std::unexpected("is outside the range of " + name);
  }
  return value;
}

consteval std::expected<bound, std::string>
floating_in(const bound value, const numeric_type type, const std::string& name) {
  double number = value.floating;
  if (value.form == bound_form::integer) {
    // Reject integers that round on conversion to double or reach 2^64.
    const auto converted = static_cast<double>(value.magnitude);
    if (converted >= 0x1p64 ||
        static_cast<std::uint64_t>(converted) != value.magnitude) {
      return std::unexpected("is not exactly a " + name);
    }
    number = value.negative ? -converted : converted;
  }
  if (!is_finite(number)) {
    return std::unexpected("is not finite");
  }
  const double magnitude = number < 0.0 ? -number : number;
  if (type.single &&
      (magnitude > static_cast<double>(std::numeric_limits<float>::max()) ||
       static_cast<double>(static_cast<float>(number)) != number)) {
    return std::unexpected("is not exactly a " + name);
  }
  return floating_bound(number);
}

consteval std::expected<bound, std::string> bound_in(const bound value,
                                                     const std::meta::info type) {
  const auto numeric = numeric_type_of(type);
  const auto name = display(type);
  return numeric.floating ? floating_in(value, numeric, name)
                          : integer_in(value, numeric, name);
}

// A bound of a float is the number a float equal to it is written as.
consteval bound written_bound(const float value) {
  return floating_bound(written_number(value));
}

// The bound that schemas publish and checks compare with.
consteval bound normalized(const bound value, const std::meta::info type) {
  const auto exact = *bound_in(value, type);
  return numeric_type_of(type).single
             ? written_bound(static_cast<float>(exact.floating))
             : exact;
}

consteval std::partial_ordering compare(const bound left, const bound right) {
  if (left.form == bound_form::floating) {
    return left.floating <=> right.floating;
  }
  if (left.negative != right.negative) {
    return left.negative ? std::partial_ordering::less : std::partial_ordering::greater;
  }
  return left.negative ? right.magnitude <=> left.magnitude
                       : left.magnitude <=> right.magnitude;
}

consteval bound next_above(const bound value, const numeric_type type) {
  if (!type.floating) {
    return value.negative ? integer_bound(true, value.magnitude - 1U)
                          : integer_bound(false, value.magnitude + 1U);
  }
  // Finite floats of equal sign are ordered by bit pattern; past +-0 is denorm_min.
  if (type.single) {
    const auto number = static_cast<float>(value.floating);
    const auto bits = std::bit_cast<std::uint32_t>(number);
    return written_bound(
        number == 0.0F ? std::numeric_limits<float>::denorm_min()
                       : std::bit_cast<float>(number > 0.0F ? bits + 1U : bits - 1U));
  }
  const auto bits = std::bit_cast<std::uint64_t>(value.floating);
  return floating_bound(
      value.floating == 0.0
          ? std::numeric_limits<double>::denorm_min()
          : std::bit_cast<double>(value.floating > 0.0 ? bits + 1U : bits - 1U));
}

struct range_end {
  bound value{};
  bool exclusive{};
  std::string_view field{};
};

consteval std::optional<range_end> lower_end(const range& bounds) {
  if (is_set(bounds.min)) {
    return range_end{.value = bounds.min, .field = "min"};
  }
  if (is_set(bounds.exclusive_min)) {
    return range_end{
        .value = bounds.exclusive_min, .exclusive = true, .field = "exclusive_min"};
  }
  return std::nullopt;
}

consteval std::optional<range_end> upper_end(const range& bounds) {
  if (is_set(bounds.max)) {
    return range_end{.value = bounds.max, .field = "max"};
  }
  if (is_set(bounds.exclusive_max)) {
    return range_end{
        .value = bounds.exclusive_max, .exclusive = true, .field = "exclusive_max"};
  }
  return std::nullopt;
}

consteval std::array<range_end, 2> range_ends(const range& bounds,
                                              const std::meta::info type) {
  const auto numeric = numeric_type_of(type);
  const double largest = numeric.single
                             ? static_cast<double>(std::numeric_limits<float>::max())
                             : std::numeric_limits<double>::max();
  auto lower = lower_end(bounds).value_or(range_end{
      .value = numeric.floating ? floating_bound(-largest)
                                : integer_bound(true, numeric.lowest_magnitude)});
  auto upper = upper_end(bounds).value_or(
      range_end{.value = numeric.floating ? floating_bound(largest)
                                          : integer_bound(false, numeric.maximum)});
  lower.value = normalized(lower.value, type);
  upper.value = normalized(upper.value, type);
  return {lower, upper};
}

consteval bool admits_value(const range_end& lower, const range_end& upper,
                            const std::meta::info type) {
  if (compare(lower.value, upper.value) == 0) {
    return !lower.exclusive && !upper.exclusive;
  }
  if (!lower.exclusive || !upper.exclusive) {
    return true;
  }
  return compare(next_above(lower.value, numeric_type_of(type)), upper.value) < 0;
}

consteval std::string range_bounds_problem(const range& bounds,
                                           const std::meta::info type) {
  for (const auto& [field, value] :
       {std::pair{"min", bounds.min}, std::pair{"exclusive_min", bounds.exclusive_min},
        std::pair{"max", bounds.max},
        std::pair{"exclusive_max", bounds.exclusive_max}}) {
    if (!is_set(value)) {
      continue;
    }
    if (const auto converted = bound_in(value, type); !converted) {
      return std::string{"carries a schemacpp::range whose "} + field + ", " +
             bound_text(value) + ", " + converted.error();
    }
  }
  return {};
}

consteval std::string range_problem(const range& bounds, const std::meta::info type) {
  const auto lower = lower_end(bounds);
  const auto upper = upper_end(bounds);
  if (!lower && !upper) {
    return "carries a schemacpp::range that sets no bound";
  }
  if (is_set(bounds.min) && is_set(bounds.exclusive_min)) {
    return "carries a schemacpp::range that sets both min and exclusive_min";
  }
  if (is_set(bounds.max) && is_set(bounds.exclusive_max)) {
    return "carries a schemacpp::range that sets both max and exclusive_max";
  }
  if (auto text = range_bounds_problem(bounds, type); !text.empty()) {
    return text;
  }
  const auto [low, high] = range_ends(bounds, type);
  if (lower && upper && compare(low.value, high.value) > 0) {
    return "carries a schemacpp::range whose " + owned_text(low.field) + ", " +
           bound_text(low.value) + ", exceeds its " + owned_text(high.field) + ", " +
           bound_text(high.value);
  }
  if (!admits_value(low, high, type)) {
    return "carries a schemacpp::range that no value of " + display(type) +
           " satisfies";
  }
  return {};
}

// True when shortest decimal equals exact binary value (schema/decoder parity).
consteval bool is_exact_decimal(const double factor) {
  return compare(shortest_decimal(factor), exact_decimal_of(factor)) == 0;
}

consteval std::string multiple_problem(const multiple_of& multiple,
                                       const std::meta::info type) {
  if (!is_set(multiple.value)) {
    return "carries a schemacpp::multiple_of that sets no value";
  }
  const auto prefix = "carries a schemacpp::multiple_of whose value, " +
                      bound_text(multiple.value) + ", ";
  const auto factor = bound_in(multiple.value, type);
  if (!factor) {
    return prefix + factor.error();
  }
  if (factor->form == bound_form::floating
          ? factor->floating <= 0.0
          : factor->negative || factor->magnitude == 0U) {
    return prefix + "is not positive";
  }
  if (factor->form == bound_form::floating && !is_exact_decimal(factor->floating)) {
    return prefix +
           "is not exactly that decimal in binary, so the schema's decimal multiples "
           "of it are not the decoder's binary ones; use a binary fraction such as "
           "0.5, or an integer member that counts smaller units";
  }
  if (const auto written = normalized(multiple.value, type);
      factor->form == bound_form::floating && written.floating != factor->floating) {
    return prefix + "has more digits than a float is written with: it is written as " +
           bound_text(written) + ", which is not a multiple of it; use a double member";
  }
  return {};
}

consteval std::string size_problem(const std::string_view annotation,
                                   const std::size_t min, const std::size_t max) {
  if (min == 0U && max == std::numeric_limits<std::size_t>::max()) {
    return "carries a " + owned_text(annotation) + " that sets no bound";
  }
  if (min > max) {
    return "carries a " + owned_text(annotation) + " whose min, " + decimal(min) +
           ", exceeds its max, " + decimal(max);
  }
  return {};
}

consteval std::string applicability_problem(const std::meta::info annotation,
                                            const std::meta::info declared,
                                            const std::meta::info type) {
  const auto kind = kind_of(type);
  const auto name = owned_text(constraint_name(annotation));
  if (kind == value_kind::bytes && (annotation_matches(annotation, ^^length) ||
                                    annotation_matches(annotation, ^^items) ||
                                    annotation_matches(annotation, ^^pattern))) {
    return "carries " + name + ", which does not apply to " + display(declared) +
           " (encoded as a base64 string; use schemacpp::check to bound decoded "
           "byte length)";
  }
  bool applies = kind == value_kind::string;
  std::string_view members = "std::string";
  if (annotation_matches(annotation, ^^range) ||
      annotation_matches(annotation, ^^multiple_of)) {
    applies = kind == value_kind::integer || kind == value_kind::floating;
    members = "integer and floating-point";
  } else if (annotation_matches(annotation, ^^items)) {
    if (kind == value_kind::tuple || sequence_kind_of(type) == sequence_kind::exact) {
      return "carries schemacpp::items, which does not apply to " + display(declared) +
             ", whose size is fixed";
    }
    applies = kind == value_kind::sequence;
    members = "std::vector, std::inplace_vector, std::set and std::unordered_set";
  } else if (annotation_matches(annotation, ^^properties)) {
    applies = kind == value_kind::map;
    members = "map";
  }
  if (applies) {
    return {};
  }
  return "carries " + name + ", which applies to " + owned_text(members) +
         " members, not to " + display(declared);
}

consteval std::string annotation_problem(const std::meta::info annotation,
                                         const std::meta::info member) {
  const auto type = constrained_type(member);
  if (auto text = applicability_problem(annotation, value_type_of(member), type);
      !text.empty()) {
    return text;
  }
  if (annotation_matches(annotation, ^^range)) {
    return range_problem(std::meta::extract<range>(annotation), type);
  }
  if (annotation_matches(annotation, ^^multiple_of)) {
    return multiple_problem(std::meta::extract<multiple_of>(annotation), type);
  }
  if (annotation_matches(annotation, ^^pattern)) {
    return {};
  }
  const auto [min, max] = size_limits(annotation);
  if (sequence_kind_of(type) == sequence_kind::bounded && min > sequence_extent(type)) {
    return "carries a schemacpp::items whose min, " + decimal(min) +
           ", exceeds the capacity, " + decimal(sequence_extent(type));
  }
  return size_problem(constraint_name(annotation), min, max);
}

consteval std::string constraint_problem(const annotation_set& annotations) {
  for (const auto& constraint : constraint_annotations) {
    if (annotations.duplicate(constraint.what)) {
      return "has more than one " + owned_text(constraint.name) + " annotation";
    }
  }
  for (const auto annotation : annotations.values) {
    if (is_constraint(annotation)) {
      if (auto text = annotation_problem(annotation, annotations.entity);
          !text.empty()) {
        return text;
      }
    }
  }
  return {};
}

struct schema_keyword {
  std::string key{};
  std::string value{};
};

consteval std::string counted(const std::string& count, const std::string_view noun) {
  if (noun == "property" && count != "1") {
    return count + " properties";
  }
  return count + " " + owned_text(noun) + (count == "1" ? "" : "s");
}

// What a keyword asks of a value, in the words that decoding refuses one with, or
// empty. A strict schema says it in a description where it cannot use the keyword.
consteval std::string keyword_rule(const std::string_view key,
                                   const std::string& value) {
  for (const auto& [number, words] :
       {std::pair{"minimum", "must be at least "},
        std::pair{"maximum", "must be at most "},
        std::pair{"exclusiveMinimum", "must be greater than "},
        std::pair{"exclusiveMaximum", "must be less than "},
        std::pair{"multipleOf", "must be a multiple of "}}) {
    if (key == number) {
      return words + value;
    }
  }
  for (const auto& [size, noun] :
       {std::pair{"Length", "character"}, std::pair{"Items", "item"},
        std::pair{"Properties", "property"}}) {
    if (key == "min" + std::string{size}) {
      return "must have at least " + counted(value, noun);
    }
    if (key == "max" + std::string{size}) {
      return "must have at most " + counted(value, noun);
    }
  }
  if (key == "contentEncoding" && value == R"("base64")") {
    return "must be valid base64";
  }
  if (key == "uniqueItems" && value == "true") {
    return "must have no duplicate items";
  }
  return {};
}

consteval std::string fixed_size_rule(const std::size_t count) {
  return "must be an array of exactly " + counted(decimal(count), "item");
}

// The limit that an integer type sets, as the keyword that would state it.
consteval schema_keyword type_limit(const std::meta::info type, const bool lower) {
  const auto numeric = numeric_type_of(type);
  return {.key = lower ? "minimum" : "maximum",
          .value = bound_text(integer_bound(lower, lower ? numeric.lowest_magnitude
                                                         : numeric.maximum))};
}

consteval schema_keyword end_keyword(const range_end& end, const std::meta::info type,
                                     const bool lower) {
  return {.key = lower ? (end.exclusive ? "exclusiveMinimum" : "minimum")
                       : (end.exclusive ? "exclusiveMaximum" : "maximum"),
          .value = bound_text(normalized(end.value, type))};
}

consteval void append_range_keywords(std::vector<schema_keyword>& keywords,
                                     const range& bounds, const std::meta::info type) {
  if (const auto lower = lower_end(bounds)) {
    keywords.push_back(end_keyword(*lower, type, true));
  }
  if (const auto upper = upper_end(bounds)) {
    keywords.push_back(end_keyword(*upper, type, false));
  }
}

consteval std::string_view size_noun(const std::meta::info annotation) {
  return annotation_matches(annotation, ^^length)       ? "Length"
         : annotation_matches(annotation, ^^properties) ? "Properties"
                                                        : "Items";
}

consteval void append_size_keywords(std::vector<schema_keyword>& keywords,
                                    const std::string_view noun, const std::size_t min,
                                    const std::size_t max) {
  if (min != 0U) {
    keywords.push_back({.key = "min" + owned_text(noun), .value = decimal(min)});
  }
  if (max != std::numeric_limits<std::size_t>::max()) {
    keywords.push_back({.key = "max" + owned_text(noun), .value = decimal(max)});
  }
}

consteval void append_keywords_of(std::vector<schema_keyword>& keywords,
                                  const std::meta::info annotation,
                                  const std::meta::info type) {
  if (annotation_matches(annotation, ^^range)) {
    append_range_keywords(keywords, std::meta::extract<range>(annotation), type);
  } else if (annotation_matches(annotation, ^^multiple_of)) {
    keywords.push_back({.key = "multipleOf",
                        .value = bound_text(normalized(
                            std::meta::extract<multiple_of>(annotation).value, type))});
  } else if (annotation_matches(annotation, ^^pattern)) {
    std::string text{};
    append_json_string(text, annotation_text(annotation));
    keywords.push_back({.key = "pattern", .value = std::move(text)});
  } else {
    auto [min, max] = size_limits(annotation);
    if (sequence_kind_of(type) == sequence_kind::bounded) {
      max = std::min(max, sequence_extent(type));
    }
    append_size_keywords(keywords, size_noun(annotation), min, max);
  }
}

consteval std::vector<schema_keyword>
constraint_keywords(const std::meta::info member) {
  std::vector<schema_keyword> keywords{};
  for (const auto annotation : std::meta::annotations_of(member)) {
    if (is_constraint(annotation)) {
      append_keywords_of(keywords, annotation, constrained_type(member));
    }
  }
  return keywords;
}

// Floating-point constraints check both the parsed number (schema parity) and the
// converted host value (rounding onto an exclusive bound or off a multiple).
consteval std::string rounded_reason(const std::string& reason,
                                     const std::meta::info type) {
  return reason + (numeric_type_of(type).single
                       ? " even once rounded to single precision"
                       : " even once rounded to double precision");
}

struct checked_end {
  bool present{};
  bool lower{};
  bool exclusive{};
  bound value{};
  std::string_view reason{};
  std::string_view rounded_reason{};
};

struct checked_range {
  checked_end lower{};
  checked_end upper{};
};

consteval checked_end checked_end_of(const std::optional<range_end>& end,
                                     const std::meta::info type, const bool lower) {
  if (!end) {
    return {};
  }
  const auto keyword = end_keyword(*end, type, lower);
  const auto reason = keyword_rule(keyword.key, keyword.value);
  return checked_end{
      .present = true,
      .lower = lower,
      .exclusive = end->exclusive,
      .value = normalized(end->value, type),
      .reason = static_string(reason),
      .rounded_reason = numeric_type_of(type).floating
                            ? static_string(rounded_reason(reason, type))
                            : std::string_view{},
  };
}

consteval checked_range checked_range_of(const std::meta::info annotation,
                                         const std::meta::info type) {
  const auto bounds = std::meta::extract<range>(annotation);
  return {.lower = checked_end_of(lower_end(bounds), type, true),
          .upper = checked_end_of(upper_end(bounds), type, false)};
}

// Keeps odd * 2^two_exponent for exact testing of parsed integer inputs.
struct checked_multiple {
  bound value{};
  std::uint64_t odd{};
  int two_exponent{};
  std::string_view reason{};
  std::string_view rounded_reason{};
};

consteval checked_multiple checked_multiple_of(const std::meta::info annotation,
                                               const std::meta::info type) {
  const auto value =
      normalized(std::meta::extract<multiple_of>(annotation).value, type);
  const auto reason = keyword_rule("multipleOf", bound_text(value));
  checked_multiple multiple{.value = value, .reason = static_string(reason)};
  if (value.form == bound_form::floating) {
    auto binary = binary_value_of(value.floating);
    for (; binary.mantissa % 2U == 0U; binary.mantissa /= 2U) {
      ++binary.exponent;
    }
    multiple.odd = binary.mantissa;
    multiple.two_exponent = binary.exponent;
    multiple.rounded_reason = static_string(rounded_reason(reason, type));
  }
  return multiple;
}

struct checked_size {
  std::size_t min{};
  std::size_t max{};
  std::string_view min_reason{};
  std::string_view max_reason{};
};

consteval checked_size checked_size_of(const std::meta::info annotation) {
  const auto [min, max] = size_limits(annotation);
  const auto noun = owned_text(size_noun(annotation));
  return {.min = min,
          .max = max,
          .min_reason = static_string(keyword_rule("min" + noun, decimal(min))),
          .max_reason = static_string(keyword_rule("max" + noun, decimal(max)))};
}

template <typename Number> consteval Number bound_value(const bound value) {
  if constexpr (std::floating_point<Number>) {
    return static_cast<Number>(value.floating);
  } else if (value.negative) {
    // Avoids signed overflow for INT64_MIN via (magnitude - 1).
    return static_cast<Number>(-static_cast<std::int64_t>(value.magnitude - 1U) - 1);
  } else {
    return static_cast<Number>(value.magnitude);
  }
}

consteval std::vector<std::meta::info>
validators_of(const std::vector<std::meta::info>& annotations) {
  std::vector<std::meta::info> validators{};
  for (const auto annotation : annotations) {
    if (annotation_matches(annotation, ^^check_t)) {
      validators.push_back(
          std::meta::template_arguments_of(std::meta::type_of(annotation))[0]);
    }
  }
  return validators;
}

consteval std::vector<std::meta::info> validators_of(const std::meta::info entity) {
  return validators_of(std::meta::annotations_of(entity));
}

template <std::meta::info Entity>
inline constexpr auto validators_v = std::define_static_array(validators_of(Entity));

template <typename Value> using validator_function = Status(const Value&);
template <typename Value>
using noexcept_validator_function = Status(const Value&) noexcept;

consteval bool is_validator_of(const std::meta::info function,
                               const std::meta::info type) {
  // Parenthesized for clang-format (does not understand ^^).
  for (const auto alias : {(^^validator_function), (^^noexcept_validator_function)}) {
    if (function == std::meta::dealias(std::meta::substitute(alias, {type}))) {
      return true;
    }
  }
  return false;
}

template <typename Pointer> inline constexpr Pointer null_pointer_v = nullptr;

// Compares reflections rather than pointers: under -fsanitize=null (UBSan), GCC 16
// does not constant-fold comparing a function's address with nullptr.
consteval bool is_null_pointer(const std::meta::info pointer) {
  // Parenthesized for clang-format (does not understand ^^).
  const auto variable = (^^null_pointer_v);
  return pointer == std::meta::constant_of(
                        std::meta::substitute(variable, {std::meta::type_of(pointer)}));
}

consteval std::meta::info
normalizer_of(const std::vector<std::meta::info>& annotations) {
  for (const auto annotation : annotations) {
    if (annotation_matches(annotation, ^^normalize_t)) {
      return std::meta::template_arguments_of(std::meta::type_of(annotation))[0];
    }
  }
  return {};
}

template <std::meta::info Entity>
inline constexpr auto normalizer_v = normalizer_of(std::meta::annotations_of(Entity));

template <typename T, typename Result> using normalizer_function = Result(T&);
template <typename T, typename Result>
using noexcept_normalizer_function = Result(T&) noexcept;

consteval std::string normalizer_problem(const annotation_set& annotations,
                                         const std::meta::info type) {
  if (annotations.duplicate<^^normalize_t>()) {
    return "has more than one schemacpp::normalize annotation";
  }
  const auto normalizer = normalizer_of(annotations.values);
  const auto pointer = std::meta::type_of(normalizer);
  if (!std::meta::is_pointer_type(pointer) ||
      !std::meta::is_function_type(std::meta::remove_pointer(pointer))) {
    return "schemacpp::normalize requires a pointer to a function";
  }
  if (is_null_pointer(normalizer)) {
    return "carries a schemacpp::normalize of a null function pointer";
  }
  const auto function = std::meta::dealias(std::meta::remove_pointer(pointer));
  for (const auto alias : {(^^normalizer_function), (^^noexcept_normalizer_function)}) {
    for (const auto result : {(^^void), (^^Status)}) {
      if (function ==
          std::meta::dealias(std::meta::substitute(alias, {type, result}))) {
        return {};
      }
    }
  }
  return "carries schemacpp::normalize with an invalid signature; a normalizer here "
         "takes " +
         display(std::meta::add_lvalue_reference(type)) +
         " and returns void or schemacpp::Status";
}

consteval std::string validator_problem(const std::meta::info validator,
                                        const std::meta::info type) {
  const auto pointer = std::meta::type_of(validator);
  if (!std::meta::is_pointer_type(pointer) ||
      !std::meta::is_function_type(std::meta::remove_pointer(pointer))) {
    return "carries schemacpp::check<" + display(validator) +
           ">, whose argument is not a pointer to a function";
  }
  if (is_null_pointer(validator)) {
    return "carries a schemacpp::check of a null function pointer";
  }
  const auto function = std::meta::dealias(std::meta::remove_pointer(pointer));
  if (!is_validator_of(function, type)) {
    return "carries schemacpp::check<&" + display(validator) +
           ">, whose validator is " + display(function) + "; a validator here takes " +
           display(std::meta::add_lvalue_reference(std::meta::add_const(type))) +
           " and returns schemacpp::Status";
  }
  return {};
}

consteval std::string validators_problem(const annotation_set& annotations,
                                         const std::meta::info type) {
  if (annotations.has<^^normalize_t>()) {
    if (auto text = normalizer_problem(annotations, type); !text.empty()) {
      return text;
    }
  }
  const auto validators = validators_of(annotations.values);
  for (const auto validator : validators) {
    if (auto text = validator_problem(validator, type); !text.empty()) {
      return text;
    }
  }
  for (std::size_t left = 0; left < validators.size(); ++left) {
    for (std::size_t right = left + 1; right < validators.size(); ++right) {
      if (validators[left] == validators[right]) {
        return "carries schemacpp::check<&" + display(validators[left]) + "> twice";
      }
    }
  }
  return {};
}

// Catches exceptions: annotations_of throws on templates/aliases inside a class.
consteval bool is_annotated_validator(const std::meta::info member) {
  try {
    return has_annotation(member, ^^validator_t);
  } catch (const std::meta::exception&) {
    return false;
  }
}

consteval std::vector<std::meta::info>
member_validators_of(const std::meta::info type) {
  std::vector<std::meta::info> validators{};
  const auto target = plain_type(type);
  if (!std::meta::is_class_type(target)) {
    return validators;
  }
  for (const auto member :
       std::meta::members_of(target, std::meta::access_context::unchecked())) {
    if (std::meta::is_function(member) && is_annotated_validator(member)) {
      validators.push_back(member);
    }
  }
  return validators;
}

template <std::meta::info Type>
inline constexpr auto member_validators_v =
    std::define_static_array(member_validators_of(Type));

consteval std::string member_validator_signature_problem(const std::meta::info fn,
                                                         const std::meta::info type) {
  const auto const_ref =
      std::meta::add_lvalue_reference(std::meta::add_const(plain_type(type)));
  if (std::meta::is_static_member(fn)) {
    if (!is_validator_of(std::meta::dealias(std::meta::type_of(fn)),
                         plain_type(type))) {
      return "must take " + display(const_ref) + " and return schemacpp::Status";
    }
    return {};
  }
  if (std::meta::dealias(std::meta::return_type_of(fn)) !=
      std::meta::dealias(^^Status)) {
    return "must return schemacpp::Status";
  }
  const auto params = std::meta::parameters_of(fn);
  if (!params.empty() && std::meta::is_explicit_object_parameter(params.front())) {
    if (params.size() != 1 ||
        std::meta::dealias(std::meta::type_of(params.front())) != const_ref) {
      return "must take only `this " + display(const_ref) + "`";
    }
    return {};
  }
  if (!std::meta::is_const(fn)) {
    return "must be const-qualified";
  }
  if (std::meta::is_rvalue_reference_qualified(fn)) {
    return "must not be &&-qualified";
  }
  if (!params.empty()) {
    return "must take no parameters";
  }
  return {};
}

consteval std::string member_validator_problem(const std::meta::info fn,
                                               const std::meta::info type) {
  const annotation_set annotations{fn, on_validator};
  if (annotations.duplicate<^^validator_t>()) {
    return "has more than one schemacpp::validator annotation";
  }
  if (annotations.misplaced != std::meta::info{}) {
    return "carries " + own_annotation_name(annotations.misplaced) +
           ", which does not apply to validator functions";
  }
  if (!std::meta::is_public(fn)) {
    return "is not public";
  }
  if (std::meta::is_deleted(fn)) {
    return "is deleted";
  }
  if (std::meta::is_constructor(fn) || std::meta::is_destructor(fn)) {
    return "is a constructor or destructor";
  }
  return member_validator_signature_problem(fn, type);
}

consteval std::string member_validators_problem(const std::meta::info type) {
  for (const auto fn : member_validators_of(type)) {
    if (auto reason = member_validator_problem(fn, type); !reason.empty()) {
      const auto name = std::meta::has_identifier(fn)
                            ? owned_text(std::meta::identifier_of(fn))
                            : display(fn);
      return "has validator member function " + name + ", which " + reason;
    }
  }
  return {};
}

consteval bool object_has_checks(const std::meta::info type) {
  if (!validators_of(type).empty() || !member_validators_of(type).empty()) {
    return true;
  }
  for (const auto member : data_members_of(type, true)) {
    if (is_flattened(member) ? object_has_checks(plain_type(std::meta::type_of(member)))
                             : !checked_constraints_of(member).empty() ||
                                   !validators_of(member).empty()) {
      return true;
    }
  }
  return false;
}

consteval bool value_has_checks(const std::meta::info reflected,
                                std::vector<std::meta::info>& visited) {
  const auto type = plain_type(reflected);
  switch (kind_of(type)) {
  case value_kind::adapted:
  case value_kind::json_object:
  case value_kind::json_array:
    return true; // Conversion or JSON kind validation can reject a value.
  case value_kind::optional:
  case value_kind::indirect:
  case value_kind::sequence:
    return value_has_checks(element_of(type), visited);
  case value_kind::map:
    return value_has_checks(mapped_of(type), visited);
  case value_kind::tuple:
    return std::ranges::any_of(
        std::meta::template_arguments_of(type),
        [&](const auto item) { return value_has_checks(item, visited); });
  case value_kind::variant:
    return std::ranges::any_of(alternatives_of(type), [&](const std::meta::info alt) {
      return alternative_kind_of(alt) != alternative_kind::null &&
             value_has_checks(alt, visited);
    });
  case value_kind::transparent:
  case value_kind::aggregate: {
    if (std::ranges::contains(visited, type)) {
      return false;
    }
    visited.push_back(type);
    if (object_has_checks(type)) {
      return true;
    }
    return std::ranges::any_of(
        data_members_of(type, true), [&](const std::meta::info member) {
          return value_has_checks(value_type_of(member), visited);
        });
  }
  default:
    return false;
  }
}

consteval bool has_checks(const std::meta::info type) {
  std::vector<std::meta::info> visited{};
  return value_has_checks(type, visited);
}

template <typename Type> inline constexpr bool has_checks_v = has_checks(^^Type);

} // namespace schemacpp::detail
