#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <meta>
#include <optional>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/failure.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

// Strict reflected JSON decoder walking json_node; reports up to max_issues errors.
namespace scrydantic::detail {

template <typename Type>
[[nodiscard]] decode_result<Type> read_value(const json_node view,
                                             const decode_cursor& here);

// Coerced values live in decode_cursor::keep() rather than locally in readers: an
// owning destructor or second caller stops GCC 16 from inlining hot readers.

// Parses string as JSON boolean/number when coerce_scalars is set (no padding spaces).
[[nodiscard]] inline json_node spelled_scalar(const json_node view,
                                              const decode_cursor& here) {
  constexpr auto is_space = [](const char byte) {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
  };
  if (!here.options().coerce_scalars) {
    return {};
  }
  const auto text = view.string();
  if (!text || text->empty() || is_space(text->front()) || is_space(text->back())) {
    return {};
  }
  auto spelled = JsonView::parse(*text);
  if (!spelled) {
    return {};
  }
  switch (spelled->kind()) {
  case JsonKind::boolean:
  case JsonKind::signed_integer:
  case JsonKind::unsigned_integer:
  case JsonKind::number:
    return json_node{here.keep(std::move(*spelled))};
  default:
    return {};
  }
}

// Parses string as JSON array/object if coerce_structures and depth <= max_json_depth.
[[nodiscard]] inline json_node spelled_structure(const json_node view,
                                                 const decode_cursor& here,
                                                 const JsonKind kind) {
  if (!here.options().coerce_structures) {
    return {};
  }
  const auto text = view.string();
  if (!text) {
    return {};
  }
  auto spelled = JsonView::parse(*text);
  if (!spelled || spelled->kind() != kind ||
      here.depth() + spelled->depth() > max_json_depth) {
    return {};
  }
  return json_node{here.keep(std::move(*spelled))};
}

template <typename Integer>
consteval std::string_view integer_limit_reason(const bool lower) {
  const auto numeric = numeric_type_of(^^Integer);
  const auto limit = lower ? integer_bound(true, numeric.lowest_magnitude)
                           : integer_bound(false, numeric.maximum);
  return static_string((lower ? "must be at least " : "must be at most ") +
                       bound_text(limit));
}

template <typename Integer>
[[nodiscard]] decode_result<Integer> read_integer(const json_node view,
                                                  const decode_cursor& here) {
  const auto narrow = [&here](const auto value) -> decode_result<Integer> {
    if (std::cmp_less(value, std::numeric_limits<Integer>::min())) {
      return here.fail(IssueKind::out_of_range, integer_limit_reason<Integer>(true));
    }
    if (std::cmp_greater(value, std::numeric_limits<Integer>::max())) {
      return here.fail(IssueKind::out_of_range, integer_limit_reason<Integer>(false));
    }
    return static_cast<Integer>(value);
  };
  if (const auto value = view.signed_integer()) {
    return narrow(*value);
  }
  if (const auto value = view.unsigned_integer()) {
    return narrow(*value);
  }
  if (const json_node spelled = spelled_scalar(view, here)) {
    return read_integer<Integer>(spelled, here);
  }
  return here.fail(IssueKind::wrong_type, "must be an integer");
}

template <typename Float>
[[nodiscard]] decode_result<Float> read_float(const json_node view,
                                              const decode_cursor& here) {
  // All 64-bit ints fit in float; cast directly to avoid double rounding.
  static_assert(std::numeric_limits<Float>::max_exponent > 64);
  double value = 0.0;
  switch (view.kind()) {
  case JsonKind::signed_integer:
    return static_cast<Float>(*view.signed_integer());
  case JsonKind::unsigned_integer:
    return static_cast<Float>(*view.unsigned_integer());
  case JsonKind::number:
    value = *view.number();
    break;
  default:
    if (const json_node spelled = spelled_scalar(view, here)) {
      return read_float<Float>(spelled, here);
    }
    return here.fail(IssueKind::wrong_type, "must be a number");
  }

  // Check narrower float bounds against the rounding midpoint `past`.
  if (!std::isfinite(value)) {
    return here.fail(IssueKind::out_of_range, "must be a finite in-range number");
  }
  if constexpr (!std::same_as<Float, double>) {
    constexpr Float largest = std::numeric_limits<Float>::max();
    constexpr auto maximum = static_cast<double>(largest);
    constexpr double past =
        maximum +
        ((maximum - static_cast<double>(std::nextafter(largest, Float{0}))) / 2.0);
    if (value <= -past || value >= past) {
      return here.fail(IssueKind::out_of_range, "must be a finite in-range number");
    }
  }
  const auto converted = static_cast<Float>(value);
  if (value != 0.0 && converted == Float{0}) {
    return here.fail(IssueKind::out_of_range, "must be a finite in-range number");
  }
  return converted;
}

template <typename Enum>
[[nodiscard]] decode_result<Enum> read_enum(const json_node view,
                                            const decode_cursor& here) {
  if (view.kind() != JsonKind::string) {
    return here.fail(IssueKind::wrong_type, "must be an enumerator name");
  }
  if (const auto value = find_enumerator<Enum>(*view.string())) {
    return *value;
  }
  return here.fail(IssueKind::unknown_enumerator,
                   std::string{"is not a declared enumerator; must be one of: "} +
                       std::string{enumerator_names(^^Enum)});
}

[[nodiscard]] inline std::size_t code_points(const std::string_view text) noexcept {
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
// (rounding); `[[maybe_unused]]` Source splits decode/validate specializations.
template <typename Number, typename Source>
[[nodiscard]] bool meets_end(const Number value, const Number limit,
                             const checked_end& end, [[maybe_unused]] const Source view,
                             const decode_cursor& here) {
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if (!within(compare_parsed(view, static_cast<double>(limit)), end)) {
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
[[nodiscard]] bool meets_range(const Number value, const Source view,
                               const decode_cursor& here) {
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

// Floats from json_node check parsed then converted; `[[maybe_unused]]` Source splits
// decode/validate specializations (see meets_size).
template <std::meta::info Constraint, typename Number, typename Source>
[[nodiscard]] bool meets_multiple(const Number value,
                                  [[maybe_unused]] const Source view,
                                  const decode_cursor& here) {
  constexpr checked_multiple multiple = checked_multiple_of(Constraint, ^^Number);
  constexpr auto factor = bound_value<Number>(multiple.value);
  if constexpr (std::floating_point<Number> && std::same_as<Source, json_node>) {
    if (!is_parsed_multiple(view, multiple, static_cast<double>(factor))) {
      here.report(IssueKind::violated_constraint, multiple.reason);
      return false;
    }
    if (std::fmod(value, factor) != Number{0}) {
      here.report(IssueKind::violated_constraint, multiple.rounded_reason);
      return false;
    }
  } else if constexpr (std::floating_point<Number>) {
    if (std::fmod(value, factor) != Number{0}) {
      here.report(IssueKind::violated_constraint, multiple.reason);
      return false;
    }
  } else if (value % factor != 0) {
    here.report(IssueKind::violated_constraint, multiple.reason);
    return false;
  }
  return true;
}

// `Source` splits decode() vs validate() into distinct specializations: GCC 16 emits
// duplicate symbols if one annotation-keyed specialization is reached from two
// non-inlined instantiations.
template <std::meta::info Constraint, typename Source>
[[nodiscard]] bool meets_size(const std::size_t size, const decode_cursor& here) {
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
[[nodiscard]] bool meets(const Value& value, const Source view,
                         const decode_cursor& here) {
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
[[nodiscard]] bool accepts_member(const Value& value, Source view,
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
    // Re-parse coerced string scalar for floating-point constraints on json_node.
    if constexpr (std::floating_point<Value> && std::same_as<Source, json_node> &&
                  !checked_constraints_v<Member>.empty()) {
      if (here.options().coerce_scalars) {
        if (const json_node spelled = spelled_scalar(view, here)) {
          view = spelled;
        }
      }
    }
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

template <typename Type, std::meta::info Member>
inline constexpr std::size_t field_position_v = [] {
  std::size_t position = 0;
  while (field_layouts_v<Type>[position].member != Member) {
    ++position;
  }
  return position;
}();

template <typename Type>
using field_values = std::array<json_node, field_layouts_v<Type>.size()>;

inline void report_unknown_key(const std::string_view key, const decode_cursor& here) {
  std::string reason{"contains unknown member "};
  append_json_string(reason, key);
  here.report(IssueKind::unknown_member, reason);
}

// Linear merge of sorted object keys and sorted field_layouts_v<Type>.
template <typename Type, bool Tagged>
[[nodiscard]] bool pair_members(const json_node view, const decode_cursor& here,
                                field_values<Type>& found) {
  bool known = true;
  const auto undeclared = [&here, &known](const std::string_view key) {
    if constexpr (!ignores_unknown(^^Type)) {
      if ((!Tagged || key != tag_key_of(^^Type)) && !here.stopped()) {
        report_unknown_key(key, here);
        known = false;
      }
    }
  };
  const std::size_t size = view.size();
  std::size_t position = 0;
  [[maybe_unused]] std::size_t slot = 0;
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    for (; position < size; ++position) {
      const std::string_view key = view.key_at(position);
      const auto order = key <=> field.key_view();
      if (std::is_gt(order)) {
        break;
      }
      if (std::is_eq(order)) {
        found[slot] = view.value_at(position);
        ++position;
        break;
      }
      undeclared(key);
    }
    ++slot;
  }
  for (; position < size; ++position) {
    undeclared(view.key_at(position));
  }
  return known;
}

template <std::meta::info Member, typename Value, typename Target>
[[nodiscard]] bool read_member_value(Target& target, const json_node found,
                                     const decode_cursor& here) {
  auto decoded = read_value<Value>(found, here);
  if (!decoded) {
    return false;
  }
  if constexpr (!checked_constraints_v<Member>.empty() ||
                !validators_v<Member>.empty()) {
    if (!accepts_member<Member>(*decoded, found, here)) {
      return false;
    }
  }
  target = std::move(*decoded);
  return true;
}

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool read_member(Owner& object, const json_node found,
                               const decode_cursor& parent) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  constexpr std::string_view key = field.key_view();
  using Value = std::remove_cv_t<typename[:value_type_of(Member):]>;
  const decode_cursor here = parent.member(key);
  if (found) {
    if constexpr (field.default_on_error) {
      decode_report trial{.options = parent.options(),
                          .on_recovery = parent.on_recovery()};
      if (!read_member_value<Member, Value>(object.[:Member:], found,
                                                             here.with_report(trial))) {
        if (const auto on_recovery = trial.on_recovery) {
          (*on_recovery)(decode_error(std::move(trial)));
        }
        if constexpr (field.omit_null) {
          object.[:Member:].reset();
        }
      }
      return true;
    }
    return read_member_value<Member, Value>(object.[:Member:], found, here);
  }
  if constexpr (field.omit_null) {
    object.[:Member:].reset();
  } else if constexpr (field.required) {
    here.report(IssueKind::missing_member, "is a required member");
    return false;
  }
  return true;
}

consteval bool is_declared_after(const std::meta::info later,
                                 const std::meta::info member) {
  const auto members = data_members_of(std::meta::parent_of(member));
  return std::ranges::find(members, later) > std::ranges::find(members, member);
}

consteval std::string_view required_when_given(const std::string_view key) {
  std::string reason{"is required when "};
  append_json_string(reason, key);
  reason += " is given";
  return static_string(reason);
}

// Enforces that no defaulted parameter is omitted before a supplied later one.
template <typename Root, std::meta::info Member>
[[nodiscard]] bool leaves_out_the_rest(const field_values<Root>& found,
                                       const decode_cursor& parent) {
  if (found[field_position_v<Root, Member>]) {
    return true;
  }
  template for (constexpr std::meta::info later : declared_members_v<Root>) {
    if constexpr (is_defaulted_argument(later) && is_declared_after(later, Member)) {
      if (found[field_position_v<Root, later>]) {
        constexpr std::string_view key =
            field_layouts_v<Root>[field_position_v<Root, Member>].key_view();
        constexpr std::string_view reason = required_when_given(
            field_layouts_v<Root>[field_position_v<Root, later>].key_view());
        parent.member(key).report(IssueKind::missing_member, reason);
        return false;
      }
    }
  }
  return true;
}

// Intentionally duplicates read_object()'s loop: sharing it degrades GCC 16 codegen for
// non-flattening classes.
template <typename Root, typename Flattened>
[[nodiscard]] bool read_flattened(Flattened& object, const field_values<Root>& found,
                                  const decode_cursor& here) {
  bool valid = true;
  template for (constexpr std::meta::info member : declared_members_v<Flattened>) {
    if (here.stopped()) {
      return false;
    }
    if constexpr (is_flattened(member)) {
      if (!read_flattened<Root>(object.[:member:], found, here)) {
        valid = false;
      }
    } else if (!read_member<Root, member>(object, found[field_position_v<Root, member>],
                                          here)) {
      valid = false;
    }
  }
  return valid && passes_checks<^^Flattened>(object, here);
}

template <typename Type, bool Tagged>
[[nodiscard]] bool read_object(Type& object, json_node view,
                               const decode_cursor& here) {
  if (view.kind() != JsonKind::object) {
    view = spelled_structure(view, here, JsonKind::object);
    if (!view) {
      here.report(IssueKind::wrong_type, "must be an object");
      return false;
    }
  }
  field_values<Type> found{};
  bool valid = pair_members<Type, Tagged>(view, here, found);
  template for (constexpr std::meta::info member : declared_members_v<Type>) {
    if (here.stopped()) {
      return false;
    }
    // Only synthesized argument objects have defaulted parameters (and never flatten).
    if constexpr (is_defaulted_argument(member)) {
      if (!leaves_out_the_rest<Type, member>(found, here)) {
        valid = false;
      }
    }
    if constexpr (is_flattened(member)) {
      if (!read_flattened<Type>(object.[:member:], found, here)) {
        valid = false;
      }
    } else if (!read_member<Type, member>(object, found[field_position_v<Type, member>],
                                          here)) {
      valid = false;
    }
  }
  return valid && passes_checks<^^Type>(object, here);
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_transparent(const json_node view,
                                                   const decode_cursor& here) {
  constexpr std::meta::info member = transparent_member_of(^^Type);
  using Inner = std::remove_cv_t<typename[:value_type_of(member):]>;
  auto decoded = read_value<Inner>(view, here);
  if (!decoded) {
    return decode_failed<Type>();
  }
  if constexpr (!checked_constraints_v<member>.empty() ||
                !validators_v<member>.empty()) {
    if (!accepts_member<member>(*decoded, view, here)) {
      return decode_failed<Type>();
    }
  }
  Type value = Type();
  value.[:member:] = std::move(*decoded);
  if (!passes_checks<^^Type>(value, here)) {
    return decode_failed<Type>();
  }
  return value;
}

// Value-initialized (`Type()`), not `{}`: std::indirect's default constructor is
// explicit.
template <typename Type, bool Tagged>
[[nodiscard]] decode_result<Type> read_in_place(const json_node view,
                                                const decode_cursor& here) {
  Type value = Type();
  if (!read_object<Type, Tagged>(value, view, here)) {
    return decode_failed<Type>();
  }
  return value;
}

template <typename Variant, std::meta::info Alternative>
[[nodiscard]] decode_result<Variant> read_alternative(const json_node view,
                                                      const decode_cursor& here) {
  using Type = typename[:Alternative:];
  constexpr auto held = [](Type&& value) {
    return Variant{std::in_place_type<Type>, std::move(value)};
  };
  if constexpr (alternative_kind_of(Alternative) == alternative_kind::null) {
    return decode_result<Variant>{std::in_place, std::in_place_type<Type>};
  } else if constexpr (is_tagged_alternative(Alternative)) {
    return read_in_place<Type, true>(view, here).transform(held);
  } else {
    return read_value<Type>(view, here).transform(held);
  }
}

template <typename Variant>
[[nodiscard]] decode_result<Variant> read_tagged(const json_node view,
                                                 const decode_cursor& here) {
  // Checks guarantee a single tag_key across tagged alternatives.
  static constexpr std::string_view key_of_tag =
      tag_key_of(kind_alternative_v<Variant, alternative_kind::object>);
  static constexpr std::string_view tags = tag_names(^^Variant);
  constexpr std::meta::info without_tag = default_alternative_of(^^Variant);
  const decode_cursor tag = here.member(key_of_tag);
  const auto discriminator = view.find(key_of_tag);
  if (!discriminator) {
    if constexpr (without_tag != std::meta::info{}) {
      return read_alternative<Variant, without_tag>(view, here);
    } else {
      tag.report(IssueKind::missing_tag,
                 std::string{"is a required member; must be one of: "} +
                     std::string{tags});
      return decode_failed<Variant>();
    }
  }

  const auto selected = discriminator.string();
  template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
    if constexpr (is_tagged_alternative(alternative)) {
      if (selected == *tag_of(alternative)) {
        return read_alternative<Variant, alternative>(view, here);
      }
    }
  }
  tag.report(IssueKind::unknown_tag,
             std::string{"must be one of: "} + std::string{tags});
  return decode_failed<Variant>();
}

template <typename Variant, alternative_kind Kind>
[[nodiscard]] decode_result<Variant> read_kind(const json_node view,
                                               const decode_cursor& here) {
  constexpr std::meta::info alternative = kind_alternative_v<Variant, Kind>;
  if constexpr (!has_kind_v<Variant, Kind>) {
    static constexpr std::string_view reason = accepted_kinds_reason(^^Variant);
    here.report(IssueKind::wrong_type, reason);
    return decode_failed<Variant>();
  } else if constexpr (is_tagged_alternative(alternative)) {
    return read_tagged<Variant>(view, here);
  } else {
    return read_alternative<Variant, alternative>(view, here);
  }
}

template <typename Integer>
[[nodiscard]] bool holds_integer(const json_node view) noexcept {
  if (const auto value = view.signed_integer()) {
    return std::in_range<Integer>(*value);
  }
  return std::in_range<Integer>(*view.unsigned_integer());
}

// Out-of-range integer falls back to floating alternative if present.
template <typename Variant>
[[nodiscard]] decode_result<Variant> read_integer_kind(const json_node view,
                                                       const decode_cursor& here) {
  using enum alternative_kind;
  if constexpr (has_kind_v<Variant, integer> && has_kind_v<Variant, number>) {
    using Integer =
        typename[:unwrap_transparent(kind_alternative_v<Variant, integer>):];
    if (!holds_integer<Integer>(view)) {
      return read_kind<Variant, number>(view, here);
    }
  }
  return read_kind<Variant, has_kind_v<Variant, integer> ? integer : number>(view,
                                                                             here);
}

template <typename Variant>
[[nodiscard]] json_node spelled_alternative(const json_node view,
                                            const decode_cursor& here) {
  using enum alternative_kind;
  json_node spelled{};
  if constexpr (has_kind_v<Variant, boolean> || has_kind_v<Variant, integer> ||
                has_kind_v<Variant, number>) {
    spelled = spelled_scalar(view, here);
  }
  if constexpr (has_kind_v<Variant, array>) {
    if (!spelled) {
      spelled = spelled_structure(view, here, JsonKind::array);
    }
  }
  if constexpr (has_kind_v<Variant, object>) {
    if (!spelled) {
      spelled = spelled_structure(view, here, JsonKind::object);
    }
  }
  return spelled;
}

// Variants with a string alternative never coerce strings.
template <typename Variant>
[[nodiscard]] decode_result<Variant> read_variant(json_node view,
                                                  const decode_cursor& here) {
  using enum alternative_kind;
  JsonKind kind = view.kind();
  if constexpr (!has_kind_v<Variant, string>) {
    if (kind == JsonKind::string) {
      if (const json_node spelled = spelled_alternative<Variant>(view, here)) {
        view = spelled;
        kind = view.kind();
      }
    }
  }
  switch (kind) {
  case JsonKind::null:
    return read_kind<Variant, null>(view, here);
  case JsonKind::boolean:
    return read_kind<Variant, boolean>(view, here);
  case JsonKind::signed_integer:
  case JsonKind::unsigned_integer:
    return read_integer_kind<Variant>(view, here);
  case JsonKind::number:
    return read_kind<Variant, number>(view, here);
  case JsonKind::string:
    return read_kind<Variant, string>(view, here);
  case JsonKind::array:
    return read_kind<Variant, array>(view, here);
  case JsonKind::object:
    return read_kind<Variant, object>(view, here);
  }
  std::unreachable();
}

template <typename Optional>
[[nodiscard]] decode_result<Optional> read_optional(const json_node view,
                                                    const decode_cursor& here) {
  if (view.kind() == JsonKind::null) {
    return Optional{std::nullopt};
  }
  return read_value<typename Optional::value_type>(view, here)
      .transform([](typename Optional::value_type&& value) {
        return Optional{std::move(value)};
      });
}

template <typename Indirect>
[[nodiscard]] decode_result<Indirect> read_indirect(const json_node view,
                                                    const decode_cursor& here) {
  using Owned = typename Indirect::value_type;
  return read_value<Owned>(view, here).transform([](Owned&& value) {
    return Indirect{std::in_place, std::move(value)};
  });
}

template <typename Vector>
[[nodiscard]] decode_result<Vector> read_vector(json_node view,
                                                const decode_cursor& here) {
  if (view.kind() != JsonKind::array) {
    view = spelled_structure(view, here, JsonKind::array);
    if (!view) {
      return here.fail(IssueKind::wrong_type, "must be an array");
    }
  }
  Vector values{};
  const std::size_t size = view.size();
  values.reserve(size);
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    if (auto decoded = read_value<typename Vector::value_type>(view.at(index),
                                                               here.element(index))) {
      values.push_back(std::move(*decoded));
    } else {
      valid = false;
    }
  }
  if (!valid) {
    return std::unexpected(decode_failure::reported);
  }
  return values;
}

template <typename Array>
[[nodiscard]] decode_result<Array> read_array(json_node view,
                                              const decode_cursor& here) {
  constexpr std::string_view reason = "must be an array of the declared fixed size";
  // Value-initialized for the same std::indirect reason as read_in_place.
  Array values = Array();
  if (view.kind() != JsonKind::array) {
    view = spelled_structure(view, here, JsonKind::array);
    if (!view) {
      return here.fail(IssueKind::wrong_type, reason);
    }
  }
  if (view.size() != values.size()) {
    return here.fail(IssueKind::wrong_size, reason);
  }
  bool valid = true;
  for (std::size_t index = 0; index < values.size() && !here.stopped(); ++index) {
    if (auto decoded = read_value<typename Array::value_type>(view.at(index),
                                                              here.element(index))) {
      values[index] = std::move(*decoded);
    } else {
      valid = false;
    }
  }
  if (!valid) {
    return std::unexpected(decode_failure::reported);
  }
  return values;
}

template <typename Map>
[[nodiscard]] decode_result<Map> read_map(json_node view, const decode_cursor& here) {
  if (view.kind() != JsonKind::object) {
    view = spelled_structure(view, here, JsonKind::object);
    if (!view) {
      return here.fail(IssueKind::wrong_type, "must be an object");
    }
  }
  Map values{};
  const std::size_t size = view.size();
  if constexpr (requires { values.reserve(size); }) {
    values.reserve(size);
  }
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    const std::string_view key = view.key_at(index);
    if (auto decoded = read_value<typename Map::mapped_type>(view.value_at(index),
                                                             here.entry(key))) {
      // Keys arrive in std::less order, making end() an O(1) hint for std::map.
      values.insert_or_assign(values.end(), std::string{key}, std::move(*decoded));
    } else {
      valid = false;
    }
  }
  if (!valid) {
    return std::unexpected(decode_failure::reported);
  }
  return values;
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_plain_leaf(json_node view,
                                                  const decode_cursor& here) {
  if constexpr (std::same_as<Type, bool>) {
    if (view.kind() != JsonKind::boolean) {
      view = spelled_scalar(view, here);
      if (!view || view.kind() != JsonKind::boolean) {
        return here.fail(IssueKind::wrong_type, "must be a boolean");
      }
    }
    return *view.boolean();
  } else if constexpr (std::same_as<Type, std::string>) {
    if (view.kind() != JsonKind::string) {
      return here.fail(IssueKind::wrong_type, "must be a string");
    }
    return std::string{*view.string()};
  } else {
    return Json{.text = std::string{view.source()}};
  }
}

template <typename Type>
decode_result<Type> read_value(const json_node view, const decode_cursor& here) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::integer) {
    return read_integer<Type>(view, here);
  } else if constexpr (kind == value_kind::floating) {
    return read_float<Type>(view, here);
  } else if constexpr (kind == value_kind::enumeration) {
    return read_enum<Type>(view, here);
  } else if constexpr (kind == value_kind::optional) {
    return read_optional<Type>(view, here);
  } else if constexpr (kind == value_kind::indirect) {
    return read_indirect<Type>(view, here);
  } else if constexpr (kind == value_kind::vector) {
    return read_vector<Type>(view, here);
  } else if constexpr (kind == value_kind::array) {
    return read_array<Type>(view, here);
  } else if constexpr (kind == value_kind::map) {
    return read_map<Type>(view, here);
  } else if constexpr (kind == value_kind::variant) {
    return read_variant<Type>(view, here);
  } else if constexpr (kind == value_kind::transparent) {
    return read_transparent<Type>(view, here);
  } else if constexpr (kind == value_kind::aggregate) {
    return read_in_place<Type, false>(view, here);
  } else {
    return read_plain_leaf<Type>(view, here);
  }
}

template <typename Type>
[[nodiscard]] Result<Type> decode(const JsonView& view,
                                  const DecodeOptions& options = {},
                                  std::optional<RecoveryHandler> on_recovery = {}) {
  decode_report report{.options = options, .on_recovery = on_recovery};
  return read_value<Type>(json_node{view}, decode_cursor{report})
      .transform_error(
          [&report](decode_failure) { return decode_error(std::move(report)); });
}

} // namespace scrydantic::detail
