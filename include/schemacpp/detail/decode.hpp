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
#include <schemacpp/decode_options.hpp>
#include <schemacpp/detail/checks.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/detail/validate.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

// Strict reflected JSON decoder walking json_node; reports up to max_issues errors.
namespace schemacpp::detail {

template <typename Type>
[[nodiscard]] decode_result<Type> read_value(const json_node view,
                                             const decode_cursor& here);

// Parse a quoted boolean or number directly into the decode's scalar slot.
[[nodiscard]] inline json_node spelled_scalar(const json_node view,
                                              const decode_cursor& here) {
  if (here.options().coerce_scalars) {
    if (const auto text = view.string();
        text && json::parse_scalar(*text, here.scalar())) {
      return json_node{&here.scalar()};
    }
  }
  return {};
}

// Coerced structures own the strings and subtrees used while reading children.
// Keeping them in the cursor keeps destruction off the hot scalar paths.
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

// Positions within a coerced string refer to decoded bytes, not the outer input.
[[nodiscard]] inline bool check_spelling(const json_node spelled,
                                         const decode_cursor& here) {
  if (here.options().reject_duplicate_keys) {
    if (const auto error = spelled.duplicate_error()) {
      here.report_duplicate_key("contains " + error->description);
      return false;
    }
  }
  return true;
}

[[nodiscard]] inline bool read_structure(json_node& view, const decode_cursor& here,
                                         const JsonKind kind,
                                         const std::string_view reason) {
  if (view.kind() == kind) {
    return true;
  }
  view = spelled_structure(view, here, kind);
  if (!view) {
    here.report(IssueKind::wrong_type, reason);
    return false;
  }
  return check_spelling(view, here);
}

template <typename Integer>
consteval std::string_view integer_limit_reason(const bool lower) {
  const auto numeric = numeric_type_of(^^Integer);
  const auto limit = lower ? integer_bound(true, numeric.lowest_magnitude)
                           : integer_bound(false, numeric.maximum);
  return static_string(keyword_rule(lower ? "minimum" : "maximum", bound_text(limit)));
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
  // Test the kind before extracting the payload. GCC can then elide the
  // optional temporaries, just as it does for floating-point conversions.
  switch (view.kind()) {
  case JsonKind::signed_integer:
    return narrow(*view.signed_integer());
  case JsonKind::unsigned_integer:
    return narrow(*view.unsigned_integer());
  default:
    if (const json_node spelled = spelled_scalar(view, here)) {
      return read_integer<Integer>(spelled, here);
    }
    return here.fail(IssueKind::wrong_type, "must be an integer");
  }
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

template <std::meta::info Entity, typename Value>
[[nodiscard]] bool normalize_value(Value& value, const decode_cursor& here) {
  constexpr auto fn = normalizer_v<Entity>;
  if constexpr (std::is_void_v<decltype([:fn:](value))>) {
    [:fn:](value);
  } else if (const Status status = [:fn:](value); !status) {
    here.reject(status.error());
    return false;
  }
  return true;
}

// Members with no decode-time checks share one reader per value type.
// Naming the member in that instantiation needlessly duplicates it on wide models.
consteval std::meta::info input_checks(const std::meta::info member) {
  for (const auto annotation : std::meta::annotations_of(member)) {
    if (annotation_matches(annotation, ^^check_t) ||
        annotation_matches(annotation, ^^normalize_t) ||
        is_checked_constraint(annotation)) {
      return member;
    }
  }
  return {};
}

template <std::meta::info Member, typename Value>
[[nodiscard]] bool accepts_decoded_member(Value& value, json_node view,
                                          const decode_cursor& here) {
  if constexpr (normalizer_v<Member> != std::meta::info{}) {
    if constexpr (kind_of(^^Value) == value_kind::optional) {
      return !value || accepts_decoded_member<Member>(*value, view, here);
    } else if constexpr (kind_of(^^Value) == value_kind::indirect) {
      return accepts_decoded_member<Member>(*value, view, here);
    } else if constexpr (std::floating_point<Value>) {
      const Value before = value;
      if (!normalize_value<Member>(value, here)) {
        return false;
      }
      if (value != before) {
        return accepts_member<Member>(value, no_json{}, here);
      }
      // An unchanged float must still satisfy constraints before rounding.
    } else {
      return normalize_value<Member>(value, here) &&
             validate_value(value, here, here.depth()) &&
             accepts_member<Member>(value, no_json{}, here);
    }
  }
  if constexpr (kind_of(constrained_type(Member)) == value_kind::floating &&
                !checked_constraints_v<Member>.empty()) {
    // A successful read_float from a string has just populated this slot.
    // Check the parsed integer or number before any narrowing or rounding.
    if (view.kind() == JsonKind::string) {
      view = json_node{&here.scalar()};
    }
  }
  return accepts_member<Member>(value, view, here);
}

struct aliased_input {
  json_node value{};
  std::string_view spelling{};
  bool conflict{};

  [[nodiscard]] explicit operator bool() const noexcept {
    return static_cast<bool>(value);
  }

  [[nodiscard]] bool match(const json_node node, const std::string_view key,
                           const decode_cursor& here) {
    if (!value) {
      value = node;
      spelling = key;
      return true;
    }
    if (!conflict && !here.stopped()) {
      std::string reason{"cannot be supplied with "};
      append_json_string(reason, spelling);
      reason += " because both name the same field";
      here.member(key).report(IssueKind::conflicting_member, reason);
    }
    conflict = true;
    return false;
  }
};

template <typename Type>
using field_values =
    std::array<std::conditional_t<alias_count_v<Type> != 0, aliased_input, json_node>,
               field_layouts_v<Type>.size()>;

inline void report_unknown_key(const std::string_view key, const decode_cursor& here) {
  std::string reason{"contains unknown member "};
  append_json_string(reason, key);
  here.report(IssueKind::unknown_member, reason, key);
}

// Keep the merge compact when one field has several spellings.
template <typename Type>
[[nodiscard]] bool pair_aliased(const json_node view, const decode_cursor& here,
                                field_values<Type>& found, auto undeclared) {
  bool unique = true;
  auto next = decode_keys_v<Type>.begin();
  const auto end = decode_keys_v<Type>.end();
  const auto size = view.size();
  for (std::size_t i = 0; i < size; ++i) {
    const auto key = view.key_at(i);
    while (next != end && next->key < key) {
      ++next;
    }
    if (next == end || next->key != key) {
      undeclared(key, i);
    } else {
      if (!found[next->slot].match(view.value_at(i), next->key, here)) {
        unique = false;
      }
      ++next;
    }
  }
  return unique;
}

template <typename Map>
[[nodiscard]] bool read_extra(Map& values, const std::string_view key,
                              const json_node node, const decode_cursor& parent) {
  const auto here = parent.entry(key);
  auto value = read_value<typename Map::mapped_type>(node, here);
  if (!value) {
    return false;
  }
  // Input arrives in key order. Hint end() for ascending maps, still
  // detecting equivalent names under a custom comparator.
  const auto previous = values.size();
  values.emplace_hint(values.end(), std::string{key}, std::move(*value));
  if (values.size() == previous) {
    here.report(IssueKind::conflicting_member,
                "cannot be distinguished from another key by the extension map");
    return false;
  }
  return true;
}

template <typename Type, bool Tagged>
void prepare_extra(Type& object, const std::size_t size) {
  auto& values = extra_store(object);
  values.clear();
  if constexpr (requires { values.reserve(size); }) {
    // Avoid allocating for an object containing just its declared fields.
    constexpr auto known = field_layouts_v<Type>.size() + (Tagged ? 1U : 0U);
    if (size > known) {
      values.reserve(size - known);
    }
  }
}

struct paired_keys {
  bool valid{true};
  bool captured{true};
};

// Linear merge of sorted object keys and the accepted input spellings.
template <typename Type, bool Tagged>
[[nodiscard]] paired_keys pair_members(const json_node view, const decode_cursor& here,
                                       field_values<Type>& found, Type& object) {
  paired_keys keys{};
  if constexpr (has_extra_v<Type>) {
    prepare_extra<Type, Tagged>(object, view.size());
  }
  const auto undeclared = [&](const std::string_view key, const std::size_t index) {
    if constexpr (!ignores_unknown(^^Type)) {
      if ((!Tagged || key != tag_key_of(^^Type)) && !here.stopped()) {
        if constexpr (has_extra_v<Type>) {
          if (!read_extra(extra_store(object), key, view.value_at(index), here)) {
            keys.captured = false;
            keys.valid = false;
          }
        } else {
          report_unknown_key(key, here);
          keys.valid = false;
        }
      }
    }
  };
  if constexpr (alias_count_v<Type> != 0) {
    if (!pair_aliased<Type>(view, here, found, undeclared)) {
      keys.valid = false;
    }
  } else {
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
        undeclared(key, position);
      }
      ++slot;
    }
    for (; position < size; ++position) {
      undeclared(view.key_at(position), position);
    }
  }
  return keys;
}

// Bound work on untrusted maps and arrays before allocating storage or reading
// any values, so that no element or adapter conversion runs past a maximum.
// The regular member check still enforces both bounds on the decoded value.
template <std::meta::info Member, typename Value>
[[nodiscard]] decode_result<Value> read_field_value(json_node view,
                                                    const decode_cursor& here) {
  constexpr auto limit = input_limit_v<Member>;
  if constexpr (limit.size.max != std::numeric_limits<std::size_t>::max()) {
    if (view.kind() != JsonKind::null) {
      if (!read_structure(view, here, limit.kind, limit.kind_reason)) {
        return decode_failed<Value>();
      }
      if (view.size() > limit.size.max) {
        return here.fail(IssueKind::violated_constraint, limit.size.max_reason);
      }
    }
  }
  return read_value<Value>(view, here);
}

template <std::meta::info Member, typename Value, typename Target>
[[nodiscard]] bool read_member_value(Target& target, const json_node found,
                                     const decode_cursor& here) {
  // Write owning text directly only when no later check can reject it.
  // A recoverable field must retain its initializer on every failure path.
  constexpr bool checked = Member != std::meta::info{};
  if constexpr (std::same_as<Target, Value> && !checked) {
    if constexpr (std::same_as<Value, std::string>) {
      if (const auto text = found.string()) {
        target.assign(*text);
        return true;
      }
    } else if constexpr (std::same_as<Value, Json>) {
      if (here.options().canonicalize_json) {
        target = found.to_json();
      } else {
        target.text.assign(found.source());
      }
      return true;
    }
  }
  auto decoded = read_field_value<Member, Value>(found, here);
  if (!decoded) {
    return false;
  }
  if constexpr (checked) {
    if (!accepts_decoded_member<Member>(*decoded, found, here)) {
      return false;
    }
  }
  target = std::move(*decoded);
  return true;
}

// Members the input left out, by field position, for the recheck after a
// class normalizer.
template <typename Root>
using field_defaults = std::array<bool, field_layouts_v<Root>.size()>;

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool fallback_member(Owner& object, const decode_cursor& parent,
                                   field_defaults<Root>& defaulted) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  using Value = std::remove_cv_t<typename[:value_type_of(Member):]>;
  defaulted[field_position_v<Root, Member>] = true;
  if constexpr (field.omit_null) {
    object.[:Member:].reset();
  } else if constexpr (has_checks_v<Value> || !checked_constraints_v<Member>.empty() ||
                       !validators_v<Member>.empty()) {
    return parent.check_default([&] {
      return validate_member<Root, Member>(object, parent, parent.depth() + 1);
    });
  }
  return true;
}

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool
read_member(Owner& object, const json_node found, const decode_cursor& parent,
            field_defaults<Root>& defaulted,
            const std::string_view key =
                field_layouts_v<Root>[field_position_v<Root, Member>].key_view()) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  using Value = std::remove_cv_t<typename[:value_type_of(Member):]>;
  const decode_cursor here = parent.member(key);
  if (!found) {
    if constexpr (field.required) {
      here.report(IssueKind::missing_member, "is a required member");
      return false;
    } else {
      if (parent.options().require_all_members) {
        here.report(IssueKind::missing_member, "is a required member");
        return false;
      }
      return fallback_member<Root, Member>(object, parent, defaulted);
    }
  }
  constexpr auto checks = input_checks(Member);
  if constexpr (field.default_on_error) {
    const auto outcome = here.try_member([&] {
      return read_member_value<checks, Value>(object.[:Member:], found, here);
    });
    if (outcome != decode_cursor::attempt::fallback) {
      return outcome == decode_cursor::attempt::accepted;
    }
    return fallback_member<Root, Member>(object, parent, defaulted);
  } else {
    return read_member_value<checks, Value>(object.[:Member:], found, here);
  }
}

// Do not validate or recover either value when the input was ambiguous.
template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool read_member(Owner& object, const aliased_input& input,
                               const decode_cursor& parent,
                               field_defaults<Root>& defaulted) {
  if (input.conflict) {
    return false;
  }
  constexpr auto field = field_layouts_v<Root>[field_position_v<Root, Member>];
  return read_member<Root, Member>(object, input.value, parent, defaulted,
                                   input ? input.spelling : field.key_view());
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

// A class normalizer can change any field. Check the resulting members before
// class validators. Members the input left out are checked like initializers,
// so a trusted default stays trusted. This extra pass is opt-in and never
// normalizes.
template <typename Root, typename Type>
[[nodiscard]] bool recheck_class(const Type& value, const decode_cursor& here,
                                 const std::span<const bool> defaulted) {
  if constexpr (!has_checks_v<Type>) {
    return true;
  } else {
    const auto depth = here.depth();
    if (depth == max_json_depth) {
      return true;
    }
    bool extra_valid = true;
    if constexpr (!std::same_as<Root, Type> && has_extra_v<Type>) {
      using Map = std::remove_cvref_t<decltype(extra_store(value))>;
      if constexpr (has_checks_v<Map>) {
        extra_valid = validate_map(extra_store(value), here, depth + 1);
      }
    }
    return validate_object<Root>(value, here, depth + 1, extra_valid, defaulted);
  }
}

template <typename Type>
[[nodiscard]] bool finish_class(Type& value, const decode_cursor& here) {
  if constexpr (normalizer_v<^^Type> != std::meta::info{}) {
    return normalize_value<^^Type>(value, here) &&
           validate_value(value, here, here.depth());
  } else {
    return passes_checks<^^Type>(value, here);
  }
}

template <typename Root, typename Type>
[[nodiscard]] bool finish_class(Type& value, const decode_cursor& here,
                                const field_defaults<Root>& defaulted) {
  if constexpr (normalizer_v<^^Type> != std::meta::info{}) {
    return normalize_value<^^Type>(value, here) &&
           recheck_class<Root>(value, here, defaulted);
  } else {
    return passes_checks<^^Type>(value, here);
  }
}

// Intentionally duplicates read_object()'s loop: sharing it degrades GCC 16 codegen for
// non-flattening classes.
template <typename Root, typename Flattened>
[[nodiscard]] bool read_flattened(Flattened& object, const field_values<Root>& found,
                                  const decode_cursor& here, const bool extra_valid,
                                  field_defaults<Root>& defaulted) {
  // Sibling validators may still run. Only the owner of a failed extension
  // and its ancestors contain a partial map.
  bool valid = !has_extra_v<Flattened> || extra_valid;
  template for (constexpr std::meta::info member : declared_members_v<Flattened>) {
    if (here.stopped()) {
      return false;
    }
    if constexpr (is_flattened(member)) {
      if (!read_flattened<Root>(object.[:member:], found, here, extra_valid,
                                                 defaulted)) {
        valid = false;
      }
    } else if (!read_member<Root, member>(object, found[field_position_v<Root, member>],
                                          here, defaulted)) {
      valid = false;
    }
  }
  return valid && finish_class<Root>(object, here, defaulted);
}

template <typename Type, bool Tagged>
[[nodiscard]] bool read_object(Type& object, json_node view,
                               const decode_cursor& here) {
  if (!read_structure(view, here, JsonKind::object, "must be an object")) {
    return false;
  }
  field_values<Type> found{};
  field_defaults<Type> defaulted{};
  const auto keys = pair_members<Type, Tagged>(view, here, found, object);
  bool valid = keys.valid;
  template for (constexpr std::meta::info member : declared_members_v<Type>) {
    if (here.stopped()) {
      return false;
    }
    // Only synthesized argument objects have defaulted parameters (and never flatten).
    if constexpr (is_defaulted_argument(member)) {
      if (!here.options().require_all_members &&
          !leaves_out_the_rest<Type, member>(found, here)) {
        valid = false;
      }
    }
    if constexpr (is_flattened(member)) {
      if (!read_flattened<Type>(object.[:member:], found, here, keys.captured,
                                                 defaulted)) {
        valid = false;
      }
    } else if (!read_member<Type, member>(object, found[field_position_v<Type, member>],
                                          here, defaulted)) {
      valid = false;
    }
  }
  return valid && finish_class<Type>(object, here, defaulted);
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_transparent(const json_node view,
                                                   const decode_cursor& here) {
  constexpr std::meta::info member = transparent_member_of(^^Type);
  using Inner = std::remove_cv_t<typename[:value_type_of(member):]>;
  auto decoded = read_field_value<member, Inner>(view, here);
  if (!decoded) {
    return decode_failed<Type>();
  }
  if constexpr (input_checks(member) != std::meta::info{}) {
    if (!accepts_decoded_member<member>(*decoded, view, here)) {
      return decode_failed<Type>();
    }
  }
  Type value = Type();
  value.[:member:] = std::move(*decoded);
  if (!finish_class(value, here)) {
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

template <typename Variant> consteval auto tag_readers() {
  using reader = decode_result<Variant> (*)(json_node, const decode_cursor&);
  name_lookup<reader, alternatives_v<Variant>.size()> index{};
  template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
    if constexpr (is_tagged_alternative(alternative)) {
      index.insert(*tag_of(alternative), &read_alternative<Variant, alternative>);
    }
  }
  return index;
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
  // On small variants direct calls cost less than an indirect function call.
  if constexpr (alternatives_v<Variant>.size() <= 16) {
    template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
      if constexpr (is_tagged_alternative(alternative)) {
        if (selected == *tag_of(alternative)) {
          return read_alternative<Variant, alternative>(view, here);
        }
      }
    }
  } else if (selected) {
    static constexpr auto readers = tag_readers<Variant>();
    if (const auto read = readers.find(*selected)) {
      return (*read)(view, here);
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

// An integer alternative holds a JSON integer in its range, or an integer
// literal holds exactly its own value.
template <typename Integer, typename Value>
[[nodiscard]] constexpr bool holds_integer_value(const Value value) noexcept {
  if constexpr (kind_of(^^Integer) == value_kind::literal) {
    return std::cmp_equal(value, Integer::value);
  } else {
    return std::in_range<Integer>(value);
  }
}

template <typename Integer>
[[nodiscard]] bool holds_integer(const json_node view) noexcept {
  if (const auto value = view.signed_integer()) {
    return holds_integer_value<Integer>(*value);
  }
  return holds_integer_value<Integer>(*view.unsigned_integer());
}

// An integer the integer alternative cannot hold falls back to a floating
// alternative if present.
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
        if (!check_spelling(spelled, here)) {
          return decode_failed<Variant>();
        }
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

template <typename Wrapper>
[[nodiscard]] decode_result<Wrapper> read_wrapped(const json_node view,
                                                  const decode_cursor& here) {
  if constexpr (kind_of(^^Wrapper) == value_kind::optional) {
    if (view.kind() == JsonKind::null) {
      return Wrapper{std::nullopt};
    }
  }
  auto decoded = read_value<typename Wrapper::value_type>(view, here);
  if (!decoded) {
    return decode_failed<Wrapper>();
  }
  return decode_result<Wrapper>{std::in_place, std::in_place, std::move(*decoded)};
}

template <typename Sequence>
[[nodiscard]] bool read_element(Sequence& values, const std::size_t index,
                                const json_node element, const decode_cursor& here) {
  using Element = typename Sequence::value_type;
  constexpr auto kind = sequence_kind_of(^^Sequence);
  // Construct nontrivial rows directly in the reserved result vector.
  if constexpr (kind == sequence_kind::dynamic &&
                !std::is_trivially_copyable_v<Element> &&
                kind_of(^^Element) == value_kind::aggregate) {
    if (!read_object<Element, false>(values.emplace_back(), element, here)) {
      values.pop_back();
      return false;
    }
  } else {
    auto decoded = read_value<Element>(element, here);
    if (!decoded) {
      return false;
    }
    if constexpr (kind == sequence_kind::exact) {
      values[index] = std::move(*decoded);
    } else if constexpr (kind == sequence_kind::bounded) {
      values.unchecked_push_back(std::move(*decoded));
    } else if constexpr (kind == sequence_kind::set) {
      // JSON compares numbers by value, so -0 and 0 are one item to
      // uniqueItems and to the encoder, even under a comparison that tells
      // them apart.
      bool repeated = false;
      if constexpr (std::floating_point<Element>) {
        repeated = *decoded == Element{} && values.contains(-*decoded);
      }
      if (repeated || !values.insert(std::move(*decoded)).second) {
        here.report(IssueKind::violated_constraint, "duplicates an earlier item");
        return false;
      }
    } else {
      values.push_back(std::move(*decoded));
    }
  }
  return true;
}

template <typename Sequence>
[[nodiscard]] decode_result<Sequence> read_sequence(json_node view,
                                                    const decode_cursor& here) {
  constexpr auto kind = sequence_kind_of(^^Sequence);
  constexpr std::string_view reason =
      kind == sequence_kind::exact
          ? static_string(fixed_size_rule(sequence_extent(^^Sequence)))
          : "must be an array";
  // Value-initialize arrays of std::indirect, whose default constructor is explicit.
  Sequence values = Sequence();
  if (!read_structure(view, here, JsonKind::array, reason)) {
    return decode_failed<Sequence>();
  }
  const std::size_t size = view.size();
  if constexpr (kind == sequence_kind::exact) {
    if (size != values.size()) {
      return here.fail(IssueKind::wrong_size, reason);
    }
  } else if constexpr (kind == sequence_kind::bounded) {
    if (size > Sequence::capacity()) {
      constexpr auto limit =
          static_string(keyword_rule("maxItems", decimal(Sequence::capacity())));
      return here.fail(IssueKind::wrong_size, limit);
    }
  } else if constexpr (requires { values.reserve(size); }) {
    values.reserve(size);
  }
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    if (!read_element(values, index, view.at(index), here.element(index))) {
      valid = false;
    }
  }
  if (!valid) {
    return std::unexpected(decode_failure::reported);
  }
  return values;
}

template <typename Tuple, std::size_t... Index>
[[nodiscard]] decode_result<Tuple> read_tuple(json_node view, const decode_cursor& here,
                                              std::index_sequence<Index...>) {
  constexpr std::string_view reason = static_string(fixed_size_rule(sizeof...(Index)));
  if (!read_structure(view, here, JsonKind::array, reason)) {
    return decode_failed<Tuple>();
  }
  if (view.size() != sizeof...(Index)) {
    return here.fail(IssueKind::wrong_size, reason);
  }
  // List-initialization reads left to right. Construct the tuple only after
  // all slots succeed, so none of its elements needs a default constructor.
  [[maybe_unused]] std::tuple slots{
      (here.stopped() ? decode_failed<std::tuple_element_t<Index, Tuple>>()
                      : read_value<std::tuple_element_t<Index, Tuple>>(
                            view.at(Index), here.element(Index)))...};
  if (!(std::get<Index>(slots).has_value() && ...)) {
    return decode_failed<Tuple>();
  }
  return decode_result<Tuple>{std::in_place, std::move(*std::get<Index>(slots))...};
}

template <typename Map>
[[nodiscard]] decode_result<Map> read_map(json_node view, const decode_cursor& here) {
  if (!read_structure(view, here, JsonKind::object, "must be an object")) {
    return decode_failed<Map>();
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
[[nodiscard]] decode_result<Type> read_bytes(const json_node view,
                                             const decode_cursor& here) {
  if (view.kind() != JsonKind::string) {
    return here.fail(IssueKind::wrong_type, "must be a base64 string");
  }
  auto decoded = decode_base64(*view.string());
  if (!decoded) {
    constexpr auto reason =
        static_string(keyword_rule("contentEncoding", R"("base64")"));
    return here.fail(IssueKind::violated_constraint, reason);
  }
  if constexpr (std::same_as<Type, std::vector<std::byte>>) {
    return std::move(*decoded);
  } else {
    return Type{decoded->begin(), decoded->end()};
  }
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
  } else if constexpr (kind_of(^^Type) == value_kind::bytes) {
    return read_bytes<Type>(view, here);
  } else if constexpr (std::same_as<Type, Json>) {
    return here.options().canonicalize_json ? view.to_json()
                                            : Json{.text = std::string{view.source()}};
  } else {
    constexpr bool object = std::same_as<Type, JsonObject>;
    if (!read_structure(view, here, object ? JsonKind::object : JsonKind::array,
                        object ? "must be an object" : "must be an array")) {
      return decode_failed<Type>();
    }
    return Type{.text = here.options().canonicalize_json ? view.to_json().text
                                                         : std::string{view.source()}};
  }
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_adapted(const json_node view,
                                               const decode_cursor& here) {
  using Adapter = adapter<Type>;
  auto wire = read_value<typename Adapter::wire_type>(view, here);
  if (!wire) {
    return decode_failed<Type>();
  }
  auto result = Adapter::from_wire(std::move(*wire));
  if (!result) {
    here.reject(result.error());
    return decode_failed<Type>();
  }
  return std::move(*result);
}

// A value of the literal's JSON type that differs from it violates the
// constant, whatever the width of the C++ scalar that spells it.
template <typename Type>
[[nodiscard]] decode_result<Type> read_literal(json_node view,
                                               const decode_cursor& here) {
  using Scalar = literal_scalar<Type>;
  if constexpr (std::same_as<Scalar, std::string_view>) {
    const auto text = view.string();
    if (!text) {
      return here.fail(IssueKind::wrong_type, "must be a string");
    }
    if (*text == Type::value) {
      return Type{};
    }
  } else if constexpr (kind_of(^^Scalar) == value_kind::integer) {
    if (!view.signed_integer() && !view.unsigned_integer()) {
      view = spelled_scalar(view, here);
      if (!view || (!view.signed_integer() && !view.unsigned_integer())) {
        return here.fail(IssueKind::wrong_type, "must be an integer");
      }
    }
    if (holds_integer<Type>(view)) {
      return Type{};
    }
  } else {
    const auto decoded = read_value<Scalar>(view, here);
    if (!decoded) {
      return decode_failed<Type>();
    }
    if (*decoded == Type::value) {
      return Type{};
    }
  }
  static constexpr auto reason =
      static_string("must equal " + owned_text(literal_json_v<Type>));
  return here.fail(IssueKind::violated_constraint, reason);
}

template <typename Type>
decode_result<Type> read_value(const json_node view, const decode_cursor& here) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::integer) {
    return read_integer<Type>(view, here);
  } else if constexpr (kind == value_kind::floating) {
    return read_float<Type>(view, here);
  } else if constexpr (kind == value_kind::literal) {
    return read_literal<Type>(view, here);
  } else if constexpr (kind == value_kind::enumeration) {
    return read_enum<Type>(view, here);
  } else if constexpr (kind == value_kind::optional || kind == value_kind::indirect) {
    return read_wrapped<Type>(view, here);
  } else if constexpr (kind == value_kind::sequence) {
    return read_sequence<Type>(view, here);
  } else if constexpr (kind == value_kind::tuple) {
    return read_tuple<Type>(view, here,
                            std::make_index_sequence<std::tuple_size_v<Type>>{});
  } else if constexpr (kind == value_kind::map) {
    return read_map<Type>(view, here);
  } else if constexpr (kind == value_kind::variant) {
    return read_variant<Type>(view, here);
  } else if constexpr (kind == value_kind::adapted) {
    return read_adapted<Type>(view, here);
  } else if constexpr (kind == value_kind::transparent) {
    return read_transparent<Type>(view, here);
  } else if constexpr (kind == value_kind::aggregate) {
    return read_in_place<Type, false>(view, here);
  } else {
    return read_plain_leaf<Type>(view, here);
  }
}

template <typename Type>
[[nodiscard]] Result<Type> decode(const json_node input,
                                  const DecodeOptions& options = {},
                                  std::optional<RecoveryHandler> on_recovery = {}) {
  if (options.reject_duplicate_keys) {
    if (const auto error = input.duplicate_error()) {
      return Result<Type>{std::unexpect,
                          invalid_json_error("JSON input was rejected", *error)};
    }
  }
  decode_report report{.options = options, .on_recovery = on_recovery};
  return read_value<Type>(input, decode_cursor{report})
      .transform_error(
          [&report](decode_failure) { return decode_error(std::move(report)); });
}

} // namespace schemacpp::detail
