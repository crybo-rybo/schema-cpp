#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <meta>
#include <optional>
#include <schemacpp/decode_options.hpp>
#include <schemacpp/detail/checks.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_scanner.hpp>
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
[[nodiscard]] bool read_into(Type& target, json_node view, const decode_cursor& here);

template <typename Type>
[[nodiscard]] decode_result<Type> read_value(const json_node view,
                                             const decode_cursor& here);

// Parse a quoted boolean or number directly into the decode's scalar slot.
[[gnu::noinline]] [[nodiscard]] inline json_node
spelled_scalar_slow(const json_node view, const decode_cursor& here) {
  if (const auto text = view.string();
      text && json::parse_scalar(*text, here.scalar())) {
    return json_node{&here.scalar()};
  }
  return {};
}

[[nodiscard]] inline json_node spelled_scalar(const json_node view,
                                              const decode_cursor& here) {
  if (!here.options().coerce_scalars) [[likely]] {
    return {};
  }
  return spelled_scalar_slow(view, here);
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

[[gnu::noinline]] [[nodiscard]] inline bool
read_structure_slow(json_node& view, const decode_cursor& here, const JsonKind kind,
                    const std::string_view reason) {
  view = spelled_structure(view, here, kind);
  if (!view) {
    here.report(IssueKind::wrong_type, reason);
    return false;
  }
  return check_spelling(view, here);
}

[[nodiscard]] inline bool read_structure(json_node& view, const decode_cursor& here,
                                         const JsonKind kind,
                                         const std::string_view reason) {
  if (view.kind() == kind) [[likely]] {
    return true;
  }
  return read_structure_slow(view, here, kind, reason);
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
[[nodiscard]] bool try_read_integer(Integer& target, const json_node view) noexcept {
  switch (view.kind()) {
  case JsonKind::signed_integer:
    if (const auto value = *view.signed_integer(); std::in_range<Integer>(value)) {
      target = static_cast<Integer>(value);
      return true;
    }
    return false;
  case JsonKind::unsigned_integer:
    if (const auto value = *view.unsigned_integer(); std::in_range<Integer>(value)) {
      target = static_cast<Integer>(value);
      return true;
    }
    return false;
  default:
    return false;
  }
}

template <typename Integer>
[[nodiscard]] bool read_integer_into(Integer& target, const json_node view,
                                     const decode_cursor& here) {
  const auto narrow = [&target, &here](const auto value) -> bool {
    if (std::cmp_less(value, std::numeric_limits<Integer>::min())) {
      here.report(IssueKind::out_of_range, integer_limit_reason<Integer>(true));
      return false;
    }
    if (std::cmp_greater(value, std::numeric_limits<Integer>::max())) {
      here.report(IssueKind::out_of_range, integer_limit_reason<Integer>(false));
      return false;
    }
    target = static_cast<Integer>(value);
    return true;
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
      return read_integer_into(target, spelled, here);
    }
    here.report(IssueKind::wrong_type, "must be an integer");
    return false;
  }
}

template <typename Float>
[[nodiscard]] bool convert_float(Float& target, const double value) noexcept {
  if (!std::isfinite(value)) {
    return false;
  }
  if constexpr (!std::same_as<Float, double>) {
    constexpr Float largest = std::numeric_limits<Float>::max();
    constexpr auto maximum = static_cast<double>(largest);
    constexpr double past =
        maximum +
        ((maximum - static_cast<double>(std::nextafter(largest, Float{0}))) / 2.0);
    if (value <= -past || value >= past) {
      return false;
    }
  }
  const auto converted = static_cast<Float>(value);
  if (value != 0.0 && converted == Float{0}) {
    return false;
  }
  target = converted;
  return true;
}

template <typename Float>
[[nodiscard]] bool try_read_float(Float& target, const json_node view) noexcept {
  static_assert(std::numeric_limits<Float>::max_exponent > 64);
  switch (view.kind()) {
  case JsonKind::signed_integer:
    target = static_cast<Float>(*view.signed_integer());
    return true;
  case JsonKind::unsigned_integer:
    target = static_cast<Float>(*view.unsigned_integer());
    return true;
  case JsonKind::number:
    return convert_float(target, *view.number());
  default:
    return false;
  }
}

template <typename Float>
[[nodiscard]] bool read_float_into(Float& target, const json_node view,
                                   const decode_cursor& here) {
  // All 64-bit ints fit in float; cast directly to avoid double rounding.
  static_assert(std::numeric_limits<Float>::max_exponent > 64);
  double value = 0.0;
  switch (view.kind()) {
  case JsonKind::signed_integer:
    target = static_cast<Float>(*view.signed_integer());
    return true;
  case JsonKind::unsigned_integer:
    target = static_cast<Float>(*view.unsigned_integer());
    return true;
  case JsonKind::number:
    value = *view.number();
    break;
  default:
    if (const json_node spelled = spelled_scalar(view, here)) {
      return read_float_into(target, spelled, here);
    }
    here.report(IssueKind::wrong_type, "must be a number");
    return false;
  }
  if (!convert_float(target, value)) {
    here.report(IssueKind::out_of_range, "must be a finite in-range number");
    return false;
  }
  return true;
}

template <typename Enum>
[[nodiscard]] bool read_enum_into(Enum& target, const json_node view,
                                  const decode_cursor& here) {
  if (view.kind() != JsonKind::string) [[unlikely]] {
    here.report(IssueKind::wrong_type, "must be an enumerator name");
    return false;
  }
  if (const auto value = find_enumerator<Enum>(*view.string())) [[likely]] {
    target = *value;
    return true;
  }
  static constexpr std::string_view reason =
      static_string("is not a declared enumerator; must be one of: " +
                    owned_text(enumerator_names(^^Enum)));
  here.report(IssueKind::unknown_enumerator, reason);
  return false;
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

[[gnu::noinline]] inline void report_unknown_key(const std::string_view key,
                                                 const decode_cursor& here) {
  std::string reason{"contains unknown member "};
  append_json_string(reason, key);
  here.report(IssueKind::unknown_member, reason, key);
}

[[gnu::noinline]] inline void report_missing_member(const decode_cursor& parent,
                                                    const std::string_view key) {
  parent.member(key).report(IssueKind::missing_member, "is a required member");
}

// Keep the merge compact when one field has several spellings.
template <typename Type>
[[nodiscard]] bool pair_aliased(const json::Object members, const decode_cursor& here,
                                field_values<Type>& found, auto undeclared) {
  bool unique = true;
  auto next = decode_keys_v<Type>.begin();
  const auto end = decode_keys_v<Type>.end();
  for (const auto& member : members) {
    const std::string_view key = member.key;
    const json_node node{&member.value};
    while (next != end && next->key < key) {
      ++next;
    }
    if (next == end || next->key != key) {
      undeclared(key, node);
    } else {
      if (!found[next->slot].match(node, next->key, here)) {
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
  using Mapped = typename Map::mapped_type;
  if constexpr (std::is_default_constructible_v<Mapped>) {
    Mapped decoded = Mapped();
    if (!read_into(decoded, node, here)) {
      return false;
    }
    // Input arrives in key order. Hint end() for ascending maps, still
    // detecting equivalent names under a custom comparator.
    const auto previous = values.size();
    values.emplace_hint(values.end(), std::string{key}, std::move(decoded));
    if (values.size() == previous) {
      here.report(IssueKind::conflicting_member,
                  "cannot be distinguished from another key by the extension map");
      return false;
    }
    return true;
  } else {
    auto value = read_value<Mapped>(node, here);
    if (!value) {
      return false;
    }
    const auto previous = values.size();
    values.emplace_hint(values.end(), std::string{key}, std::move(*value));
    if (values.size() == previous) {
      here.report(IssueKind::conflicting_member,
                  "cannot be distinguished from another key by the extension map");
      return false;
    }
    return true;
  }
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

template <typename Type>
void pair_declared(const json::Object members, field_values<Type>& found,
                   auto undeclared) {
  const std::size_t size = members.size();
  std::size_t position = 0;
  [[maybe_unused]] std::size_t slot = 0;
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    for (; position < size; ++position) {
      const auto& member = members[position];
      const std::string_view key = member.key;
      if (key.size() == field.key_size &&
          (field.key_size == 0 ||
           std::memcmp(key.data(), field.key, field.key_size) == 0)) [[likely]] {
        found[slot] = json_node{&member.value};
        ++position;
        break;
      }
      const auto order = key <=> field.key_view();
      if (std::is_gt(order)) {
        break;
      }
      undeclared(key, json_node{&member.value});
    }
    ++slot;
  }
  for (; position < size; ++position) {
    undeclared(members[position].key, json_node{&members[position].value});
  }
}

// Linear merge of sorted object keys and the accepted input spellings.
template <typename Type, bool Tagged>
[[nodiscard]] paired_keys pair_members(const json_node view, const decode_cursor& here,
                                       field_values<Type>& found, Type& object) {
  paired_keys keys{};
  const auto members = view.members();
  if constexpr (has_extra_v<Type>) {
    prepare_extra<Type, Tagged>(object, members.size());
  }
  const auto undeclared = [&](const std::string_view key, const json_node node) {
    if constexpr (!ignores_unknown(^^Type)) {
      if ((!Tagged || key != tag_key_of(^^Type)) && !here.stopped()) {
        if constexpr (has_extra_v<Type>) {
          if (!read_extra(extra_store(object), key, node, here)) {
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
    if (!pair_aliased<Type>(members, here, found, undeclared)) {
      keys.valid = false;
    }
  } else {
    pair_declared<Type>(members, found, undeclared);
  }
  return keys;
}

// Bound work on untrusted maps and arrays before allocating storage or reading
// any values, so that no element or adapter conversion runs past a maximum.
// The regular member check still enforces both bounds on the decoded value.
template <std::meta::info Member>
[[nodiscard]] bool check_input_limit(json_node& view, const decode_cursor& here) {
  constexpr auto limit = input_limit_v<Member>;
  if constexpr (limit.size.max != std::numeric_limits<std::size_t>::max()) {
    if (view.kind() != JsonKind::null) {
      if (!read_structure(view, here, limit.kind, limit.kind_reason)) {
        return false;
      }
      if (view.size() > limit.size.max) {
        here.report(IssueKind::violated_constraint, limit.size.max_reason);
        return false;
      }
    }
  }
  return true;
}

template <std::meta::info Member, typename Value>
[[nodiscard]] bool read_field_into(Value& target, json_node view,
                                   const decode_cursor& here) {
  return check_input_limit<Member>(view, here) && read_into(target, view, here);
}

template <std::meta::info Member, typename Value>
[[nodiscard]] decode_result<Value> read_field_value(json_node view,
                                                    const decode_cursor& here) {
  if (!check_input_limit<Member>(view, here)) {
    return decode_failed<Value>();
  }
  return read_value<Value>(view, here);
}

template <typename Value> consteval bool needs_fresh_target() {
  constexpr auto kind = kind_of(^^Value);
  return kind == value_kind::aggregate || kind == value_kind::transparent ||
         kind == value_kind::indirect || kind == value_kind::tuple ||
         (kind == value_kind::sequence &&
          sequence_kind_of(^^Value) == sequence_kind::exact);
}

template <std::meta::info Member, typename Value, bool Fresh, typename Target>
[[nodiscard]] bool read_member_direct(Target& target, const json_node found,
                                      const decode_cursor& here) {
  constexpr bool checked = Member != std::meta::info{};
  if constexpr (std::same_as<Target, Value>) {
    if constexpr (!Fresh && needs_fresh_target<Value>()) {
      target = Value();
    }
    if (!read_field_into<Member>(target, found, here)) {
      return false;
    }
    if constexpr (checked) {
      return accepts_decoded_member<Member>(target, found, here);
    }
    return true;
  } else {
    auto& slot = target.emplace();
    if (!read_field_into<Member>(slot, found, here)) {
      target.reset();
      return false;
    }
    if constexpr (checked) {
      if (!accepts_decoded_member<Member>(slot, found, here)) {
        target.reset();
        return false;
      }
    }
    return true;
  }
}

template <std::meta::info Member, typename Value, bool PreserveOnError, bool Fresh,
          typename Target>
[[nodiscard]] bool read_member_value(Target& target, const json_node found,
                                     const decode_cursor& here) {
  // Decode directly into target when rollback on error is unnecessary.
  if constexpr (!PreserveOnError && std::is_default_constructible_v<Value>) {
    return read_member_direct<Member, Value, Fresh>(target, found, here);
  }
  constexpr bool checked = Member != std::meta::info{};
  if constexpr (std::is_default_constructible_v<Value>) {
    Value decoded = Value();
    if (!read_field_into<Member>(decoded, found, here)) {
      return false;
    }
    if constexpr (checked) {
      if (!accepts_decoded_member<Member>(decoded, found, here)) {
        return false;
      }
    }
    target = std::move(decoded);
    return true;
  } else {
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
}

consteval bool has_class_normalizer(const std::meta::info type) {
  if (normalizer_of(std::meta::annotations_of(type)) != std::meta::info{}) {
    return true;
  }
  for (const auto member : data_members_of(type)) {
    if (is_flattened(member) &&
        has_class_normalizer(plain_type(std::meta::type_of(member)))) {
      return true;
    }
  }
  return false;
}

template <typename Type>
inline constexpr bool has_class_normalizer_v = has_class_normalizer(^^Type);

struct no_defaults {};

// Members the input left out, by field position, for the recheck after a
// class normalizer. Empty when the type tree has no class normalizers.
template <typename Root>
using field_defaults =
    std::conditional_t<has_class_normalizer_v<Root>,
                       std::array<bool, field_layouts_v<Root>.size()>, no_defaults>;

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool fallback_member(Owner& object, const decode_cursor& parent,
                                   field_defaults<Root>& defaulted) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  using Value = std::remove_cv_t<typename[:value_type_of(Member):]>;
  if constexpr (has_class_normalizer_v<Root>) {
    defaulted[field_position_v<Root, Member>] = true;
  }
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
  if (!found) {
    if constexpr (field.required) {
      report_missing_member(parent, key);
      return false;
    } else {
      if (parent.options().require_all_members) [[unlikely]] {
        report_missing_member(parent, key);
        return false;
      }
      return fallback_member<Root, Member>(object, parent, defaulted);
    }
  }
  const decode_cursor here = parent.member(key);
  constexpr auto checks = input_checks(Member);
  constexpr bool fresh = field.depth == 0 && (field.required || field.omit_null);
  if constexpr (field.default_on_error) {
    const auto outcome = here.try_member([&] {
      return read_member_value<checks, Value, true, fresh>(object.[:Member:], found,
                                                                            here);
    });
    if (outcome != decode_cursor::attempt::fallback) {
      return outcome == decode_cursor::attempt::accepted;
    }
    return fallback_member<Root, Member>(object, parent, defaulted);
  } else {
    return read_member_value<checks, Value, false, fresh>(object.[:Member:], found,
                                                                           here);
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
  constexpr std::size_t member_pos = field_position_v<Root, Member>;
  if (found[member_pos]) {
    return true;
  }
  constexpr auto member_layout = field_layouts_v<Root>[member_pos];
  template for (constexpr std::meta::info later : declared_members_v<Root>) {
    if constexpr (is_defaulted_argument(later)) {
      constexpr std::size_t later_pos = field_position_v<Root, later>;
      constexpr auto later_layout = field_layouts_v<Root>[later_pos];
      if constexpr (later_layout.declared_index > member_layout.declared_index) {
        if (found[later_pos]) {
          constexpr std::string_view reason =
              required_when_given(later_layout.key_view());
          parent.member(member_layout.key_view())
              .report(IssueKind::missing_member, reason);
          return false;
        }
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
[[nodiscard]] decode_result<Type> read_transparent_value(const json_node view,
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
  Type value{std::move(*decoded)};
  if (!finish_class(value, here)) {
    return decode_failed<Type>();
  }
  return value;
}

template <typename Type>
[[nodiscard]] bool read_transparent_into(Type& target, const json_node view,
                                         const decode_cursor& here) {
  constexpr std::meta::info member = transparent_member_of(^^Type);
  using Inner = std::remove_cv_t<typename[:value_type_of(member):]>;
  if constexpr (std::is_default_constructible_v<Inner>) {
    if constexpr (std::meta::has_default_member_initializer(member) &&
                  needs_fresh_target<Inner>()) {
      target.[:member:] = Inner();
    }
    if (!read_field_into<member>(target.[:member:], view, here)) {
      return false;
    }
  } else {
    auto decoded = read_field_value<member, Inner>(view, here);
    if (!decoded) {
      return false;
    }
    target.[:member:] = std::move(*decoded);
  }
  if constexpr (input_checks(member) != std::meta::info{}) {
    if (!accepts_decoded_member<member>(target.[:member:], view, here)) {
      return false;
    }
  }
  return finish_class(target, here);
}

template <typename Variant, std::meta::info Alternative>
[[nodiscard]] bool read_alternative_into(Variant& target, const json_node view,
                                         const decode_cursor& here) {
  using Type = typename[:Alternative:];
  if constexpr (alternative_kind_of(Alternative) == alternative_kind::null) {
    target.template emplace<Type>();
    return true;
  } else if constexpr (is_tagged_alternative(Alternative)) {
    return read_object<Type, true>(target.template emplace<Type>(), view, here);
  } else if constexpr (std::is_default_constructible_v<Type>) {
    return read_into(target.template emplace<Type>(), view, here);
  } else {
    auto decoded = read_value<Type>(view, here);
    if (!decoded) {
      return false;
    }
    target.template emplace<Type>(std::move(*decoded));
    return true;
  }
}

template <typename Variant> consteval auto tag_readers() {
  using reader = bool (*)(Variant&, json_node, const decode_cursor&);
  name_lookup<reader, alternatives_v<Variant>.size()> index{};
  template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
    if constexpr (is_tagged_alternative(alternative)) {
      index.insert(*tag_of(alternative), &read_alternative_into<Variant, alternative>);
    }
  }
  return index;
}

template <typename Variant>
[[nodiscard]] bool read_tagged_into(Variant& target, const json_node view,
                                    const decode_cursor& here) {
  // Checks guarantee a single tag_key across tagged alternatives.
  static constexpr std::string_view key_of_tag =
      tag_key_of(kind_alternative_v<Variant, alternative_kind::object>);
  static constexpr std::string_view missing_reason = static_string(
      "is a required member; must be one of: " + owned_text(tag_names(^^Variant)));
  static constexpr std::string_view unknown_reason =
      static_string("must be one of: " + owned_text(tag_names(^^Variant)));
  constexpr std::meta::info without_tag = default_alternative_of(^^Variant);
  const auto discriminator = view.find(key_of_tag);
  if (!discriminator) {
    if constexpr (without_tag != std::meta::info{}) {
      return read_alternative_into<Variant, without_tag>(target, view, here);
    } else {
      here.member(key_of_tag).report(IssueKind::missing_tag, missing_reason);
      return false;
    }
  }

  if (const auto selected = discriminator.string()) [[likely]] {
    // On small variants direct calls cost less than an indirect function call.
    if constexpr (alternatives_v<Variant>.size() <= 16) {
      template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
        if constexpr (is_tagged_alternative(alternative)) {
          if (*selected == *tag_of(alternative)) {
            return read_alternative_into<Variant, alternative>(target, view, here);
          }
        }
      }
    } else {
      static constexpr auto readers = tag_readers<Variant>();
      if (const auto read = readers.find(*selected)) {
        return (*read)(target, view, here);
      }
    }
  }
  here.member(key_of_tag).report(IssueKind::unknown_tag, unknown_reason);
  return false;
}

template <typename Variant, alternative_kind Kind>
[[nodiscard]] bool read_kind_into(Variant& target, const json_node view,
                                  const decode_cursor& here) {
  constexpr std::meta::info alternative = kind_alternative_v<Variant, Kind>;
  if constexpr (!has_kind_v<Variant, Kind>) {
    static constexpr std::string_view reason = accepted_kinds_reason(^^Variant);
    here.report(IssueKind::wrong_type, reason);
    return false;
  } else if constexpr (is_tagged_alternative(alternative)) {
    return read_tagged_into(target, view, here);
  } else {
    return read_alternative_into<Variant, alternative>(target, view, here);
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
[[nodiscard]] bool read_integer_kind_into(Variant& target, const json_node view,
                                          const decode_cursor& here) {
  using enum alternative_kind;
  if constexpr (has_kind_v<Variant, integer> && has_kind_v<Variant, number>) {
    using Integer =
        typename[:unwrap_transparent(kind_alternative_v<Variant, integer>):];
    if (!holds_integer<Integer>(view)) {
      return read_kind_into<Variant, number>(target, view, here);
    }
  }
  return read_kind_into<Variant, has_kind_v<Variant, integer> ? integer : number>(
      target, view, here);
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
[[nodiscard]] bool read_variant_into(Variant& target, json_node view,
                                     const decode_cursor& here) {
  using enum alternative_kind;
  JsonKind kind = view.kind();
  if constexpr (!has_kind_v<Variant, string>) {
    if (kind == JsonKind::string) {
      if (const json_node spelled = spelled_alternative<Variant>(view, here)) {
        if (!check_spelling(spelled, here)) {
          return false;
        }
        view = spelled;
        kind = view.kind();
      }
    }
  }
  switch (kind) {
  case JsonKind::null:
    return read_kind_into<Variant, null>(target, view, here);
  case JsonKind::boolean:
    return read_kind_into<Variant, boolean>(target, view, here);
  case JsonKind::signed_integer:
  case JsonKind::unsigned_integer:
    return read_integer_kind_into(target, view, here);
  case JsonKind::number:
    return read_kind_into<Variant, number>(target, view, here);
  case JsonKind::string:
    return read_kind_into<Variant, string>(target, view, here);
  case JsonKind::array:
    return read_kind_into<Variant, array>(target, view, here);
  case JsonKind::object:
    return read_kind_into<Variant, object>(target, view, here);
  }
  std::unreachable();
}

template <typename Wrapper>
[[nodiscard]] bool read_wrapped_into(Wrapper& target, const json_node view,
                                     const decode_cursor& here) {
  using Inner = typename Wrapper::value_type;
  if constexpr (kind_of(^^Wrapper) == value_kind::optional) {
    if (view.kind() == JsonKind::null) {
      target.reset();
      return true;
    }
    if constexpr (std::is_default_constructible_v<Inner>) {
      if (!read_into(target.emplace(), view, here)) {
        target.reset();
        return false;
      }
      return true;
    } else {
      auto decoded = read_value<Inner>(view, here);
      if (!decoded) {
        return false;
      }
      target.emplace(std::move(*decoded));
      return true;
    }
  } else {
    if constexpr (std::is_default_constructible_v<Inner>) {
      if (target.valueless_after_move()) {
        target = Wrapper();
      }
      return read_into(*target, view, here);
    } else {
      auto decoded = read_value<Inner>(view, here);
      if (!decoded) {
        return false;
      }
      target = Wrapper{std::in_place, std::move(*decoded)};
      return true;
    }
  }
}

template <typename Element>
[[nodiscard]] bool try_read_scalar(Element& target, const json_node element) noexcept {
  constexpr auto kind = kind_of(^^Element);
  if constexpr (kind == value_kind::integer) {
    return try_read_integer(target, element);
  } else if constexpr (kind == value_kind::floating) {
    return try_read_float(target, element);
  } else if constexpr (kind == value_kind::boolean) {
    if (element.kind() == JsonKind::boolean) {
      target = *element.boolean();
      return true;
    }
    return false;
  } else if constexpr (kind == value_kind::enumeration) {
    if (element.kind() == JsonKind::string) {
      if (const auto found = find_enumerator<Element>(*element.string())) {
        target = *found;
        return true;
      }
    }
    return false;
  } else {
    return false;
  }
}

template <typename Element>
inline constexpr bool is_fast_scalar_v = kind_of(^^Element) == value_kind::integer ||
                                         kind_of(^^Element) == value_kind::floating ||
                                         kind_of(^^Element) == value_kind::boolean ||
                                         kind_of(^^Element) == value_kind::enumeration;

template <typename Set, typename Element>
[[nodiscard]] bool insert_set_element(Set& values, Element&& item,
                                      const decode_cursor& here) {
  // JSON compares numbers by value, so -0 and 0 are one item to uniqueItems
  // and to the encoder, even under a comparison that tells them apart.
  bool repeated = false;
  if constexpr (std::floating_point<Element>) {
    repeated = item == Element{} && values.contains(-item);
  }
  if (repeated || !values.insert(std::forward<Element>(item)).second) {
    here.report(IssueKind::violated_constraint, "duplicates an earlier item");
    return false;
  }
  return true;
}

template <typename Sequence>
[[nodiscard]] bool read_element_in_place(Sequence& values, const std::size_t index,
                                         const json_node element,
                                         const decode_cursor& here) {
  using Element = typename Sequence::value_type;
  constexpr auto kind = sequence_kind_of(^^Sequence);
  if constexpr (kind == sequence_kind::exact) {
    return read_into(values[index], element, here);
  } else if constexpr (kind == sequence_kind::dynamic) {
    if constexpr (std::is_trivially_copyable_v<Element> && sizeof(Element) <= 64) {
      Element item = Element();
      if (!read_into(item, element, here)) {
        return false;
      }
      values.push_back(std::move(item));
      return true;
    } else {
      if (!read_into(values.emplace_back(), element, here)) {
        values.pop_back();
        return false;
      }
      return true;
    }
  } else if constexpr (kind == sequence_kind::bounded) {
    if (!read_into(values.unchecked_emplace_back(), element, here)) {
      values.pop_back();
      return false;
    }
    return true;
  } else {
    Element item = Element();
    return read_into(item, element, here) &&
           insert_set_element(values, std::move(item), here);
  }
}

template <typename Sequence>
[[nodiscard]] bool read_element(Sequence& values, const std::size_t index,
                                const json_node element, const decode_cursor& here) {
  using Element = typename Sequence::value_type;
  if constexpr (std::is_default_constructible_v<Element>) {
    return read_element_in_place(values, index, element, here);
  }
  constexpr auto kind = sequence_kind_of(^^Sequence);
  auto decoded = read_value<Element>(element, here);
  if (!decoded) {
    return false;
  }
  if constexpr (kind == sequence_kind::exact) {
    values[index] = std::move(*decoded);
  } else if constexpr (kind == sequence_kind::bounded) {
    values.unchecked_push_back(std::move(*decoded));
  } else if constexpr (kind == sequence_kind::set) {
    return insert_set_element(values, std::move(*decoded), here);
  } else {
    values.push_back(std::move(*decoded));
  }
  return true;
}

template <typename Sequence>
[[nodiscard]] bool read_fast_vector_into(Sequence& values, const json::Array elements,
                                         const decode_cursor& here) {
  using Element = typename Sequence::value_type;
  const std::size_t size = elements.size();
  bool valid = true;
  if constexpr (std::same_as<Element, std::string>) {
    values.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
      const json_node el{&elements[index]};
      if (el.kind() == JsonKind::string) [[likely]] {
        values.emplace_back(*el.string());
        continue;
      }
      here.element(index).report(IssueKind::wrong_type, "must be a string");
      valid = false;
      if (here.stopped()) {
        break;
      }
    }
  } else {
    values.resize(size);
    Element* const dst = values.data();
    for (std::size_t index = 0; index < size; ++index) {
      const json_node el{&elements[index]};
      if (try_read_scalar(dst[index], el)) [[likely]] {
        continue;
      }
      if (!read_into(dst[index], el, here.element(index))) {
        valid = false;
        if (here.stopped()) {
          break;
        }
      }
    }
  }
  return valid;
}

template <typename Sequence>
[[nodiscard]] bool read_sequence_into(Sequence& values, json_node view,
                                      const decode_cursor& here) {
  constexpr auto kind = sequence_kind_of(^^Sequence);
  constexpr std::string_view reason =
      kind == sequence_kind::exact ? "must be an array of the declared fixed size"
                                   : "must be an array";
  if (!read_structure(view, here, JsonKind::array, reason)) {
    return false;
  }
  const auto elements = view.elements();
  const std::size_t size = elements.size();
  if constexpr (kind == sequence_kind::exact) {
    if (size != values.size()) {
      here.report(IssueKind::wrong_size, reason);
      return false;
    }
  } else if constexpr (kind == sequence_kind::bounded) {
    if (size > Sequence::capacity()) {
      constexpr auto limit =
          static_string("must have at most " + counted(Sequence::capacity(), "item"));
      here.report(IssueKind::wrong_size, limit);
      return false;
    }
    values.clear();
  } else {
    values.clear();
    using Element = typename Sequence::value_type;
    if constexpr (kind == sequence_kind::dynamic &&
                  (is_fast_scalar_v<Element> || std::same_as<Element, std::string>)) {
      return read_fast_vector_into(values, elements, here);
    }
    if constexpr (requires { values.reserve(size); }) {
      values.reserve(size);
    }
  }
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    if (!read_element(values, index, json_node{&elements[index]},
                      here.element(index))) {
      valid = false;
    }
  }
  return valid;
}

template <typename Tuple, std::size_t... Index>
[[nodiscard]] decode_result<Tuple> read_tuple_value(json_node view,
                                                    const decode_cursor& here,
                                                    std::index_sequence<Index...>) {
  constexpr std::string_view reason = "must be an array of the declared fixed size";
  if (!read_structure(view, here, JsonKind::array, reason)) {
    return decode_failed<Tuple>();
  }
  const auto elements = view.elements();
  if (elements.size() != sizeof...(Index)) {
    return here.fail(IssueKind::wrong_size, reason);
  }
  // List-initialization reads left to right. Construct the tuple only after
  // all slots succeed, so none of its elements needs a default constructor.
  [[maybe_unused]] std::tuple slots{
      (here.stopped() ? decode_failed<std::tuple_element_t<Index, Tuple>>()
                      : read_value<std::tuple_element_t<Index, Tuple>>(
                            json_node{&elements[Index]}, here.element(Index)))...};
  if (!(std::get<Index>(slots).has_value() && ...)) {
    return decode_failed<Tuple>();
  }
  return decode_result<Tuple>{std::in_place, std::move(*std::get<Index>(slots))...};
}

template <typename Tuple, std::size_t... Index>
[[nodiscard]] bool read_tuple_into(Tuple& target, json_node view,
                                   const decode_cursor& here,
                                   std::index_sequence<Index...> seq) {
  if constexpr (!(std::is_default_constructible_v<std::tuple_element_t<Index, Tuple>> &&
                  ...)) {
    auto decoded = read_tuple_value<Tuple>(view, here, seq);
    if (!decoded) {
      return false;
    }
    target = std::move(*decoded);
    return true;
  }
  constexpr std::string_view reason = "must be an array of the declared fixed size";
  if (!read_structure(view, here, JsonKind::array, reason)) {
    return false;
  }
  const auto elements = view.elements();
  if (elements.size() != sizeof...(Index)) {
    here.report(IssueKind::wrong_size, reason);
    return false;
  }
  bool valid = true;
  ((here.stopped() ? (valid = false)
                   : (read_into(std::get<Index>(target), json_node{&elements[Index]},
                                here.element(Index))
                          ? true
                          : (valid = false))),
   ...);
  return valid;
}

template <typename Map> consteval bool is_standard_unordered_map() {
  if constexpr (!is_specialization_of(plain_type(^^Map), ^^std::unordered_map)) {
    return false;
  } else {
    using Eq = typename Map::key_equal;
    return std::same_as<Eq, std::equal_to<std::string>> ||
           std::same_as<Eq, std::equal_to<>>;
  }
}

template <typename Map>
[[nodiscard]] bool read_flat_map_into(Map& values, const json::Object members,
                                      const decode_cursor& here) {
  using Mapped = typename Map::mapped_type;
  const std::size_t size = members.size();
  typename Map::key_container_type keys{};
  typename Map::mapped_container_type mapped{};
  if constexpr (requires { keys.reserve(size); }) {
    keys.reserve(size);
  }
  if constexpr (requires { mapped.reserve(size); }) {
    mapped.reserve(size);
  }
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    const std::string_view key = members[index].key;
    const json_node node{&members[index].value};
    if constexpr (std::is_default_constructible_v<Mapped>) {
      if (read_into(mapped.emplace_back(), node, here.entry(key))) {
        keys.emplace_back(key);
      } else {
        mapped.pop_back();
        valid = false;
      }
    } else {
      if (auto decoded = read_value<Mapped>(node, here.entry(key))) {
        keys.emplace_back(key);
        mapped.push_back(std::move(*decoded));
      } else {
        valid = false;
      }
    }
  }
  if (!valid) {
    return false;
  }
  values = Map(std::sorted_unique, std::move(keys), std::move(mapped));
  return true;
}

template <typename Map>
[[nodiscard]] bool read_map_entry(Map& values, const std::string_view key,
                                  const json_node value, const decode_cursor& here) {
  using Mapped = typename Map::mapped_type;
  constexpr bool unique_ordered_map =
      is_specialization_of(plain_type(^^Map), ^^std::map) &&
      iterates_in_key_order(^^Map);
  constexpr bool unique_hash_map = is_standard_unordered_map<Map>();
  if constexpr (unique_ordered_map && std::is_default_constructible_v<Mapped>) {
    // Keys arrive strictly ascending and unique; construct the node in place.
    auto it = values.emplace_hint(values.end(), std::piecewise_construct,
                                  std::forward_as_tuple(key), std::tuple<>());
    return read_into(it->second, value, here);
  } else if constexpr (unique_hash_map && std::is_default_constructible_v<Mapped>) {
    auto [it, inserted] = values.try_emplace(std::string{key});
    return read_into(it->second, value, here);
  } else if constexpr (std::is_default_constructible_v<Mapped>) {
    Mapped decoded = Mapped();
    if (!read_into(decoded, value, here)) {
      return false;
    }
    values.insert_or_assign(values.end(), std::string{key}, std::move(decoded));
    return true;
  } else {
    auto decoded = read_value<Mapped>(value, here);
    if (!decoded) {
      return false;
    }
    values.insert_or_assign(values.end(), std::string{key}, std::move(*decoded));
    return true;
  }
}

template <typename Map>
[[nodiscard]] bool read_map_into(Map& values, json_node view,
                                 const decode_cursor& here) {
  if (!read_structure(view, here, JsonKind::object, "must be an object")) {
    return false;
  }
  const auto members = view.members();
  const std::size_t size = members.size();
  if constexpr (is_specialization_of(plain_type(^^Map), ^^std::flat_map) &&
                iterates_in_key_order(^^Map)) {
    return read_flat_map_into(values, members, here);
  }
  values.clear();
  if constexpr (requires { values.reserve(size); }) {
    values.reserve(size);
  }
  bool valid = true;
  for (std::size_t index = 0; index < size && !here.stopped(); ++index) {
    const std::string_view key = members[index].key;
    if (!read_map_entry(values, key, json_node{&members[index].value},
                        here.entry(key))) {
      valid = false;
    }
  }
  return valid;
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_bytes(const json_node view,
                                             const decode_cursor& here) {
  if (view.kind() != JsonKind::string) {
    return here.fail(IssueKind::wrong_type, "must be a base64 string");
  }
  auto decoded = decode_base64(*view.string());
  if (!decoded) {
    return here.fail(IssueKind::violated_constraint, "must be valid base64");
  }
  if constexpr (std::same_as<Type, std::vector<std::byte>>) {
    return std::move(*decoded);
  } else {
    return Type{decoded->begin(), decoded->end()};
  }
}

template <typename Type>
[[nodiscard]] bool read_plain_leaf_into(Type& target, json_node view,
                                        const decode_cursor& here) {
  if constexpr (std::same_as<Type, bool>) {
    if (view.kind() != JsonKind::boolean) {
      view = spelled_scalar(view, here);
      if (!view || view.kind() != JsonKind::boolean) {
        here.report(IssueKind::wrong_type, "must be a boolean");
        return false;
      }
    }
    target = *view.boolean();
    return true;
  } else if constexpr (std::same_as<Type, std::string>) {
    if (view.kind() != JsonKind::string) {
      here.report(IssueKind::wrong_type, "must be a string");
      return false;
    }
    target.assign(*view.string());
    return true;
  } else if constexpr (kind_of(^^Type) == value_kind::bytes) {
    auto bytes = read_bytes<Type>(view, here);
    if (!bytes) {
      return false;
    }
    target = std::move(*bytes);
    return true;
  } else {
    if constexpr (is_typed_json(kind_of(^^Type))) {
      constexpr bool object = std::same_as<Type, JsonObject>;
      if (!read_structure(view, here, object ? JsonKind::object : JsonKind::array,
                          object ? "must be an object" : "must be an array")) {
        return false;
      }
    }
    if (here.options().canonicalize_json) {
      target.text = view.to_json().text;
    } else {
      target.text.assign(view.source());
    }
    return true;
  }
}

template <typename Type>
[[nodiscard]] decode_result<Type> read_adapted(const json_node view,
                                               const decode_cursor& here) {
  using Adapter = adapter<Type>;
  using Wire = typename Adapter::wire_type;
  if constexpr (std::is_default_constructible_v<Wire>) {
    Wire wire = Wire();
    if (!read_into(wire, view, here)) {
      return decode_failed<Type>();
    }
    auto result = Adapter::from_wire(std::move(wire));
    if (!result) {
      here.reject(result.error());
      return decode_failed<Type>();
    }
    return std::move(*result);
  } else {
    auto wire = read_value<Wire>(view, here);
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
}

// A value of the literal's JSON type that differs from it violates the
// constant, whatever the width of the C++ scalar that spells it.
template <typename Type>
[[nodiscard]] bool read_literal_into(Type&, json_node view, const decode_cursor& here) {
  using Scalar = literal_scalar<Type>;
  if constexpr (std::same_as<Scalar, std::string_view>) {
    const auto text = view.string();
    if (!text) {
      here.report(IssueKind::wrong_type, "must be a string");
      return false;
    }
    if (*text == Type::value) {
      return true;
    }
  } else if constexpr (kind_of(^^Scalar) == value_kind::integer) {
    if (!view.signed_integer() && !view.unsigned_integer()) {
      view = spelled_scalar(view, here);
      if (!view || (!view.signed_integer() && !view.unsigned_integer())) {
        here.report(IssueKind::wrong_type, "must be an integer");
        return false;
      }
    }
    if (holds_integer<Type>(view)) {
      return true;
    }
  } else {
    Scalar decoded{};
    if (!read_into(decoded, view, here)) {
      return false;
    }
    if (decoded == Type::value) {
      return true;
    }
  }
  static constexpr auto reason =
      static_string("must equal " + owned_text(literal_json_v<Type>));
  here.report(IssueKind::violated_constraint, reason);
  return false;
}

template <typename Type>
bool read_into(Type& target, const json_node view, const decode_cursor& here) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::integer) {
    return read_integer_into(target, view, here);
  } else if constexpr (kind == value_kind::floating) {
    return read_float_into(target, view, here);
  } else if constexpr (kind == value_kind::literal) {
    return read_literal_into(target, view, here);
  } else if constexpr (kind == value_kind::enumeration) {
    return read_enum_into(target, view, here);
  } else if constexpr (kind == value_kind::optional || kind == value_kind::indirect) {
    return read_wrapped_into(target, view, here);
  } else if constexpr (kind == value_kind::sequence) {
    return read_sequence_into(target, view, here);
  } else if constexpr (kind == value_kind::tuple) {
    return read_tuple_into(target, view, here,
                           std::make_index_sequence<std::tuple_size_v<Type>>{});
  } else if constexpr (kind == value_kind::map) {
    return read_map_into(target, view, here);
  } else if constexpr (kind == value_kind::variant) {
    return read_variant_into(target, view, here);
  } else if constexpr (kind == value_kind::adapted) {
    auto decoded = read_adapted<Type>(view, here);
    if (!decoded) {
      return false;
    }
    target = std::move(*decoded);
    return true;
  } else if constexpr (kind == value_kind::transparent) {
    return read_transparent_into(target, view, here);
  } else if constexpr (kind == value_kind::aggregate) {
    return read_object<Type, false>(target, view, here);
  } else {
    return read_plain_leaf_into(target, view, here);
  }
}

template <typename Type>
decode_result<Type> read_value(const json_node view, const decode_cursor& here) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::adapted) {
    return read_adapted<Type>(view, here);
  } else if constexpr (std::is_default_constructible_v<Type>) {
    Type value = Type();
    if (!read_into(value, view, here)) {
      return decode_failed<Type>();
    }
    return value;
  } else if constexpr (kind == value_kind::tuple) {
    return read_tuple_value<Type>(view, here,
                                  std::make_index_sequence<std::tuple_size_v<Type>>{});
  } else if constexpr (kind == value_kind::transparent) {
    return read_transparent_value<Type>(view, here);
  } else if constexpr (kind == value_kind::indirect) {
    auto decoded = read_value<typename Type::value_type>(view, here);
    if (!decoded) {
      return decode_failed<Type>();
    }
    return decode_result<Type>{std::in_place, std::in_place, std::move(*decoded)};
  } else {
    static_assert(std::is_default_constructible_v<Type>);
    return decode_failed<Type>();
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
  if constexpr (std::is_default_constructible_v<Type>) {
    Result<Type> result{std::in_place};
    if (!read_into(*result, input, decode_cursor{report})) {
      return Result<Type>{std::unexpect, decode_error(std::move(report))};
    }
    return result;
  } else {
    return read_value<Type>(input, decode_cursor{report})
        .transform_error(
            [&report](decode_failure) { return decode_error(std::move(report)); });
  }
}

// ---- Single-pass direct-from-text streaming decoder -------------------------
// Decodes valid default-option JSON directly from text without building a DOM.
// Any syntax/UTF-8/duplicate/unknown/missing/constraint failure returns false
// before invoking user callbacks, falling back to json_input + DOM decode for
// full structured diagnostics.

struct stream_info {
  bool streamable{true};
  bool has_validators{};
  bool has_default_on_error{};
};

consteval stream_info merge_stream_info(const stream_info a, const stream_info b) {
  return {
      .streamable = a.streamable && b.streamable,
      .has_validators = a.has_validators || b.has_validators,
      .has_default_on_error = a.has_default_on_error || b.has_default_on_error,
  };
}

consteval bool is_streamable_map(const std::meta::info type) {
  if (is_specialization_of(type, ^^std::map) ||
      is_specialization_of(type, ^^std::flat_map)) {
    return iterates_in_key_order(type);
  }
  if (is_specialization_of(type, ^^std::unordered_map)) {
    const auto eq = std::meta::dealias(std::meta::template_arguments_of(type)[3]);
    // Parenthesized for clang-format (does not understand ^^).
    return eq == (^^std::equal_to<std::string>) || eq == (^^std::equal_to<>);
  }
  return false;
}

consteval stream_info stream_info_of(std::meta::info reflected,
                                     std::vector<std::meta::info>& visited);

consteval stream_info aggregate_stream_info(const std::meta::info type,
                                            std::vector<std::meta::info>& visited) {
  if (extra_field_of(type).member != std::meta::info{} ||
      normalizer_of(std::meta::annotations_of(type)) != std::meta::info{}) {
    return {.streamable = false};
  }
  stream_info info{
      .streamable = true,
      .has_validators = !validators_of(std::meta::annotations_of(type)).empty() ||
                        !member_validators_of(type).empty(),
  };
  visited.push_back(type);
  for (const auto member : data_members_of(type)) {
    if (normalizer_of(std::meta::annotations_of(member)) != std::meta::info{}) {
      info.streamable = false;
      break;
    }
    if (!validators_of(std::meta::annotations_of(member)).empty()) {
      info.has_validators = true;
    }
    if (defaults_on_error(type, member)) {
      info.has_default_on_error = true;
    }
    info = merge_stream_info(info, stream_info_of(value_type_of(member), visited));
    if (!info.streamable) {
      break;
    }
  }
  visited.pop_back();
  return info;
}

consteval stream_info transparent_stream_info(const std::meta::info type,
                                              std::vector<std::meta::info>& visited) {
  const auto member = transparent_member_of(type);
  if (normalizer_of(std::meta::annotations_of(type)) != std::meta::info{} ||
      normalizer_of(std::meta::annotations_of(member)) != std::meta::info{}) {
    return {.streamable = false};
  }
  visited.push_back(type);
  auto info = stream_info_of(value_type_of(member), visited);
  visited.pop_back();
  if (!validators_of(std::meta::annotations_of(type)).empty() ||
      !validators_of(std::meta::annotations_of(member)).empty() ||
      !member_validators_of(type).empty()) {
    info.has_validators = true;
  }
  return info;
}

consteval bool has_user_validators_in(std::meta::info reflected,
                                      std::vector<std::meta::info>& visited);

consteval bool has_aggregate_validators(const std::meta::info type,
                                        std::vector<std::meta::info>& visited) {
  if (!validators_of(std::meta::annotations_of(type)).empty() ||
      !member_validators_of(type).empty()) {
    return true;
  }
  visited.push_back(type);
  bool found = false;
  for (const auto member : data_members_of(type)) {
    if (!validators_of(std::meta::annotations_of(member)).empty() ||
        has_user_validators_in(value_type_of(member), visited)) {
      found = true;
      break;
    }
  }
  visited.pop_back();
  return found;
}

consteval bool has_user_validators_in(const std::meta::info reflected,
                                      std::vector<std::meta::info>& visited) {
  const auto type = plain_type(reflected);
  if (std::ranges::contains(visited, type)) {
    return false;
  }
  const auto kind = kind_of(type);
  if (kind <= value_kind::enumeration || kind == value_kind::adapted ||
      kind == value_kind::unsupported) {
    return false;
  }
  if (kind == value_kind::optional || kind == value_kind::indirect ||
      kind == value_kind::sequence) {
    return has_user_validators_in(element_of(type), visited);
  }
  if (kind == value_kind::map) {
    return has_user_validators_in(mapped_of(type), visited);
  }
  if (kind == value_kind::tuple) {
    return std::ranges::any_of(
        std::meta::template_arguments_of(type),
        [&](const auto item) { return has_user_validators_in(item, visited); });
  }
  if (kind == value_kind::variant) {
    return std::ranges::any_of(alternatives_of(type), [&](const auto alt) {
      return alternative_kind_of(alt) != alternative_kind::null &&
             has_user_validators_in(alt, visited);
    });
  }
  return has_aggregate_validators(type, visited);
}

// Fallback constructs a second result. Keep runtime initializers (including
// skipped fields and nested elements) on the single-construction DOM path.
template <typename T>
inline constexpr bool constant_initialization_v = constant_value<T>;

consteval stream_info composite_stream_info(const value_kind kind,
                                            const std::meta::info type,
                                            std::vector<std::meta::info>& visited) {
  if (kind == value_kind::sequence) {
    auto elem = stream_info_of(element_of(type), visited);
    if (sequence_kind_of(type) == sequence_kind::set) {
      std::vector<std::meta::info> fresh{};
      if (has_user_validators_in(element_of(type), fresh)) {
        elem.streamable = false;
      }
    }
    return elem;
  }
  if (kind == value_kind::map) {
    return is_streamable_map(type) ? stream_info_of(mapped_of(type), visited)
                                   : stream_info{.streamable = false};
  }
  if (kind == value_kind::tuple) {
    stream_info info{};
    for (const auto item : std::meta::template_arguments_of(type)) {
      info = merge_stream_info(info, stream_info_of(item, visited));
    }
    return info;
  }
  if (kind == value_kind::variant) {
    stream_info info{};
    for (const auto alt : alternatives_of(type)) {
      if (alternative_kind_of(alt) != alternative_kind::null) {
        info = merge_stream_info(info, stream_info_of(alt, visited));
      }
    }
    return info;
  }
  if (!std::meta::extract<bool>(
          std::meta::substitute((^^constant_initialization_v), {type}))) {
    return {.streamable = false};
  }
  return kind == value_kind::transparent ? transparent_stream_info(type, visited)
                                         : aggregate_stream_info(type, visited);
}

consteval stream_info stream_info_of(const std::meta::info reflected,
                                     std::vector<std::meta::info>& visited) {
  const auto type = plain_type(reflected);
  if (std::ranges::contains(visited, type)) {
    return {};
  }
  const auto kind = kind_of(type);
  if (kind <= value_kind::enumeration) {
    return {.streamable = kind != value_kind::string_view &&
                          kind != value_kind::bytes && kind != value_kind::bytes_view &&
                          !is_typed_json(kind)};
  }
  if (kind == value_kind::optional || kind == value_kind::indirect) {
    return stream_info_of(element_of(type), visited);
  }
  if (kind == value_kind::adapted || kind == value_kind::unsupported) {
    return {.streamable = false};
  }
  return composite_stream_info(kind, type, visited);
}

template <typename Type>
inline constexpr stream_info stream_info_v = [] consteval {
  std::vector<std::meta::info> visited{};
  return stream_info_of(^^Type, visited);
}();

template <typename Type>
inline constexpr bool can_stream_decode_v =
    std::is_default_constructible_v<Type> && stream_info_v<Type>.streamable &&
    !(stream_info_v<Type>.has_validators && stream_info_v<Type>.has_default_on_error);

template <typename Type>
inline constexpr bool has_user_validators_v = stream_info_v<Type>.has_validators;

[[nodiscard]] constexpr bool can_stream_options(const DecodeOptions& options) noexcept {
  return !options.coerce_scalars && !options.coerce_structures &&
         !options.validate_defaults && !options.reject_duplicate_keys &&
         !options.canonicalize_json && !options.require_all_members;
}

template <std::meta::info Constraint, typename Number>
[[nodiscard]] constexpr bool stream_meets_range(const Number value) noexcept {
  constexpr checked_range limits = checked_range_of(Constraint, ^^Number);
  if constexpr (limits.lower.present) {
    if (!within_value<true, limits.lower.exclusive>(
            value, bound_value<Number>(limits.lower.value))) {
      return false;
    }
  }
  if constexpr (limits.upper.present) {
    if (!within_value<false, limits.upper.exclusive>(
            value, bound_value<Number>(limits.upper.value))) {
      return false;
    }
  }
  return true;
}

template <std::meta::info Constraint, typename Number>
[[nodiscard]] constexpr bool stream_meets_multiple(const Number value) noexcept {
  constexpr checked_multiple multiple = checked_multiple_of(Constraint, ^^Number);
  constexpr auto factor = bound_value<Number>(multiple.value);
  if constexpr (std::floating_point<Number>) {
    return std::fmod(value, factor) == Number{0};
  } else {
    return value % factor == 0;
  }
}

template <std::meta::info Constraint>
[[nodiscard]] constexpr bool
stream_meets_length(const std::string_view value) noexcept {
  constexpr checked_size limits = checked_size_of(Constraint);
  const std::size_t bytes = value.size();
  if constexpr (limits.min != 0U) {
    if (bytes < limits.min) {
      return false;
    }
  }
  constexpr bool max_unbounded = limits.max == std::numeric_limits<std::size_t>::max();
  if (max_unbounded || bytes <= limits.max) {
    if constexpr (limits.min <= 1U) {
      return true;
    } else if constexpr (limits.min <= std::numeric_limits<std::size_t>::max() / 4U) {
      if (bytes >= limits.min * 4U) {
        return true;
      }
    }
  }
  const std::size_t cps = code_points(value);
  return cps >= limits.min && cps <= limits.max;
}

template <std::meta::info Constraint, typename Value>
[[nodiscard]] constexpr bool stream_meets(const Value& value) noexcept {
  if constexpr (annotation_matches(Constraint, ^^range)) {
    return stream_meets_range<Constraint>(value);
  } else if constexpr (annotation_matches(Constraint, ^^multiple_of)) {
    return stream_meets_multiple<Constraint>(value);
  } else if constexpr (annotation_matches(Constraint, ^^length)) {
    return stream_meets_length<Constraint>(value);
  } else {
    constexpr checked_size limits = checked_size_of(Constraint);
    return value.size() >= limits.min && value.size() <= limits.max;
  }
}

template <std::meta::info Member>
inline constexpr bool has_member_constraints_v = [] consteval {
  if constexpr (Member == std::meta::info{}) {
    return false;
  } else {
    return !checked_constraints_v<Member>.empty();
  }
}();

template <std::meta::info Member, typename Value>
[[nodiscard]] bool stream_accepts_member(const Value& value) noexcept {
  if constexpr (!has_member_constraints_v<Member>) {
    return true;
  } else if constexpr (kind_of(^^Value) == value_kind::optional) {
    return !value.has_value() || stream_accepts_member<Member>(*value);
  } else if constexpr (kind_of(^^Value) == value_kind::indirect) {
    return stream_accepts_member<Member>(*value);
  } else {
    bool met = true;
    template for (constexpr std::meta::info c : checked_constraints_v<Member>) {
      if (!stream_meets<c>(value)) {
        met = false;
      }
    }
    return met;
  }
}

template <bool ValidateAfter, typename Type>
[[nodiscard]] bool stream_read_value(Type& target, json_scanner& scanner,
                                     std::string& scratch);

template <typename Integer>
[[nodiscard]] bool stream_read_integer(Integer& target,
                                       json_scanner& scanner) noexcept {
  if constexpr (std::signed_integral<Integer>) {
    std::int64_t parsed = 0;
    if (!scanner.consume_int64(parsed) || !std::in_range<Integer>(parsed)) {
      return false;
    }
    target = static_cast<Integer>(parsed);
    return true;
  } else {
    std::uint64_t parsed = 0;
    if (!scanner.consume_uint64(parsed) || !std::in_range<Integer>(parsed)) {
      return false;
    }
    target = static_cast<Integer>(parsed);
    return true;
  }
}

template <std::meta::info Member, typename Float>
[[nodiscard]] bool stream_read_constrained_float(Float& target,
                                                 json_scanner& scanner) noexcept {
  double parsed = 0.0;
  if (!scanner.consume_double(parsed)) {
    return false;
  }
  if constexpr (std::same_as<Float, float>) {
    // Integers >= 2^53 can double-round via double; fall back for direct int->float
    // cast.
    if (std::fabs(parsed) >= 0x1p53) [[unlikely]] {
      return false;
    }
  }
  if (!convert_float(target, parsed)) {
    return false;
  }
  if constexpr (has_member_constraints_v<Member>) {
    // Integers >= 2^53 may round in double; fall back for exact parsed-integer checks.
    if (std::fabs(parsed) >= 0x1p53) [[unlikely]] {
      return false;
    }
    template for (constexpr std::meta::info c : checked_constraints_v<Member>) {
      if (!stream_meets<c>(parsed)) {
        return false;
      }
      if constexpr (std::same_as<Float, float>) {
        if (!stream_meets<c>(target)) {
          return false;
        }
      }
    }
  }
  return true;
}

template <typename Enum>
[[nodiscard]] bool stream_read_enum(Enum& target, json_scanner& scanner,
                                    std::string& scratch) {
  std::string_view name{};
  if (!scanner.consume_string_view(name, scratch)) {
    return false;
  }
  if (const auto found = find_enumerator<Enum>(name)) [[likely]] {
    target = *found;
    return true;
  }
  return false;
}

template <typename Type>
[[nodiscard]] bool stream_read_literal(json_scanner& scanner, std::string& scratch) {
  using Scalar = literal_scalar<Type>;
  if constexpr (std::same_as<Scalar, std::string_view>) {
    std::string_view text{};
    return scanner.consume_string_view(text, scratch) && text == Type::value;
  } else if constexpr (std::same_as<Scalar, bool>) {
    bool parsed = false;
    return scanner.consume_bool(parsed) && parsed == Type::value;
  } else if constexpr (kind_of(^^Scalar) == value_kind::integer) {
    if constexpr (std::signed_integral<Scalar>) {
      std::int64_t parsed = 0;
      return scanner.consume_int64(parsed) && std::cmp_equal(parsed, Type::value);
    } else {
      std::uint64_t parsed = 0;
      return scanner.consume_uint64(parsed) && std::cmp_equal(parsed, Type::value);
    }
  } else {
    Scalar parsed{};
    return stream_read_constrained_float<std::meta::info{}>(parsed, scanner) &&
           parsed == Type::value;
  }
}

template <typename Type>
[[nodiscard]] bool stream_read_leaf(Type& target, json_scanner& scanner,
                                    std::string& scratch) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::boolean) {
    return scanner.consume_bool(target);
  } else if constexpr (kind == value_kind::integer) {
    return stream_read_integer(target, scanner);
  } else if constexpr (kind == value_kind::floating) {
    return stream_read_constrained_float<std::meta::info{}>(target, scanner);
  } else if constexpr (kind == value_kind::string) {
    std::string_view text{};
    if (!scanner.consume_string_view(text, scratch)) {
      return false;
    }
    target.assign(text);
    return true;
  } else if constexpr (kind == value_kind::json) {
    std::string_view raw{};
    if (!scanner.consume_raw_value(raw)) {
      return false;
    }
    target.text.assign(raw);
    return true;
  } else if constexpr (kind == value_kind::enumeration) {
    return stream_read_enum(target, scanner, scratch);
  } else {
    return stream_read_literal<Type>(scanner, scratch);
  }
}

template <typename Element> consteval std::size_t stream_element_stride() {
  constexpr auto kind = kind_of(^^Element);
  if constexpr (kind == value_kind::floating) {
    return 12U;
  } else if constexpr (kind == value_kind::integer) {
    return sizeof(Element) >= 8U ? 8U : 4U;
  } else if constexpr (kind == value_kind::boolean) {
    return 5U;
  } else {
    return 10U;
  }
}

template <bool ValidateAfter, typename Vector>
[[nodiscard]] bool stream_read_dynamic_vector(Vector& values, json_scanner& scanner,
                                              std::string& scratch,
                                              const std::size_t max_items) {
  using Element = typename Vector::value_type;
  // Input bytes alone badly overestimate the number of large inline rows.
  // Limit speculative storage, leaving growth after actual inserts unrestricted.
  constexpr std::size_t max_rows =
      std::min<std::size_t>(8192, (128U * 1024U) / sizeof(Element));
  const std::size_t estimate =
      scanner.depth() == 1U ? scanner.remaining() / stream_element_stride<Element>()
                            : std::min<std::size_t>(4, 4096U / sizeof(Element));
  const std::size_t cap = std::min(std::min(estimate, max_items), max_rows);
  if (cap > 0U) {
    values.reserve(cap);
  }
  bool done = false;
  while (!done) {
    if (values.size() >= max_items) [[unlikely]] {
      return false;
    }
    if constexpr (std::same_as<Element, std::string>) {
      std::string_view text{};
      if (!scanner.consume_string_view(text, scratch)) {
        return false;
      }
      values.emplace_back(text);
    } else if constexpr (std::is_trivially_copyable_v<Element> &&
                         sizeof(Element) <= 64U) {
      Element item = Element();
      if (!stream_read_value<ValidateAfter>(item, scanner, scratch)) {
        return false;
      }
      values.push_back(std::move(item));
    } else {
      if (!stream_read_value<ValidateAfter>(values.emplace_back(), scanner, scratch)) {
        return false;
      }
    }
    if (!scanner.after_array_element(done)) {
      return false;
    }
  }
  return true;
}

template <bool ValidateAfter, typename Sequence>
[[nodiscard]] bool stream_read_exact_sequence(Sequence& values, json_scanner& scanner,
                                              std::string& scratch, const bool empty) {
  if (empty) {
    return values.empty();
  }
  if (values.empty()) {
    return false;
  }
  for (std::size_t i = 0; i < values.size(); ++i) {
    bool done = false;
    if (!stream_read_value<ValidateAfter>(values[i], scanner, scratch) ||
        !scanner.after_array_element(done) || done != (i + 1U == values.size())) {
      return false;
    }
  }
  return true;
}

template <bool ValidateAfter, typename Sequence>
[[nodiscard]] bool stream_read_set_or_bounded(Sequence& values, json_scanner& scanner,
                                              std::string& scratch,
                                              const std::size_t limit) {
  constexpr auto kind = sequence_kind_of(^^Sequence);
  bool done = false;
  while (!done) {
    if (values.size() >= limit) {
      return false;
    }
    if constexpr (kind == sequence_kind::bounded) {
      if (!stream_read_value<ValidateAfter>(values.unchecked_emplace_back(), scanner,
                                            scratch)) {
        return false;
      }
    } else {
      using Element = typename Sequence::value_type;
      Element item = Element();
      if (!stream_read_value<ValidateAfter>(item, scanner, scratch)) {
        return false;
      }
      bool repeated = false;
      if constexpr (std::floating_point<Element>) {
        repeated = item == Element{} && values.contains(-item);
      }
      if (repeated || !values.insert(std::move(item)).second) {
        return false;
      }
    }
    if (!scanner.after_array_element(done)) {
      return false;
    }
  }
  return true;
}

template <bool ValidateAfter, typename Sequence>
[[nodiscard]] bool stream_read_sequence(
    Sequence& values, json_scanner& scanner, std::string& scratch,
    const std::size_t max_items = std::numeric_limits<std::size_t>::max()) {
  constexpr auto kind = sequence_kind_of(^^Sequence);
  bool empty = false;
  if (!scanner.begin_array(empty)) {
    return false;
  }
  if constexpr (kind == sequence_kind::exact) {
    return stream_read_exact_sequence<ValidateAfter>(values, scanner, scratch, empty);
  } else {
    values.clear();
    if (empty) {
      return true;
    }
    if constexpr (kind == sequence_kind::dynamic) {
      return stream_read_dynamic_vector<ValidateAfter>(values, scanner, scratch,
                                                       max_items);
    } else if constexpr (kind == sequence_kind::bounded) {
      return stream_read_set_or_bounded<ValidateAfter>(
          values, scanner, scratch, std::min(Sequence::capacity(), max_items));
    } else {
      return stream_read_set_or_bounded<ValidateAfter>(values, scanner, scratch,
                                                       max_items);
    }
  }
}

template <bool ValidateAfter, typename Tuple, std::size_t... Index>
[[nodiscard]] bool stream_read_tuple(Tuple& target, json_scanner& scanner,
                                     std::string& scratch,
                                     std::index_sequence<Index...>) {
  bool empty = false;
  if (!scanner.begin_array(empty)) {
    return false;
  }
  if constexpr (sizeof...(Index) == 0U) {
    return empty;
  } else {
    if (empty) {
      return false;
    }
    auto step = [&]<std::size_t I>() -> bool {
      bool done = false;
      return stream_read_value<ValidateAfter>(std::get<I>(target), scanner, scratch) &&
             scanner.after_array_element(done) && done == (I + 1U == sizeof...(Index));
    };
    return (step.template operator()<Index>() && ...);
  }
}

template <bool ValidateAfter, typename Map>
[[nodiscard]] bool stream_read_flat_map(Map& values, json_scanner& scanner,
                                        std::string& scratch,
                                        const std::size_t max_props) {
  typename Map::key_container_type keys{};
  typename Map::mapped_container_type mapped{};
  bool done = false;
  while (!done) {
    if (keys.size() >= max_props) {
      return false;
    }
    std::string_view key{};
    if (!scanner.next_key(key, scratch)) {
      return false;
    }
    if (!keys.empty() && !(keys.back() < key)) {
      return false;
    }
    keys.emplace_back(key);
    if (!stream_read_value<ValidateAfter>(mapped.emplace_back(), scanner, scratch) ||
        !scanner.after_object_value(done)) {
      return false;
    }
  }
  values = Map(std::sorted_unique, std::move(keys), std::move(mapped));
  return true;
}

template <bool ValidateAfter, typename Map>
[[nodiscard]] bool
stream_read_map(Map& values, json_scanner& scanner, std::string& scratch,
                const std::size_t max_props = std::numeric_limits<std::size_t>::max()) {
  bool empty = false;
  if (!scanner.begin_object(empty)) {
    return false;
  }
  values.clear();
  if (empty) {
    return true;
  }
  if constexpr (is_specialization_of(plain_type(^^Map), ^^std::flat_map)) {
    return stream_read_flat_map<ValidateAfter>(values, scanner, scratch, max_props);
  }
  bool done = false;
  while (!done) {
    if (values.size() >= max_props) {
      return false;
    }
    std::string_view key{};
    if (!scanner.next_key(key, scratch)) {
      return false;
    }
    auto [it, inserted] = values.try_emplace(std::string{key});
    if (!inserted || !stream_read_value<ValidateAfter>(it->second, scanner, scratch) ||
        !scanner.after_object_value(done)) {
      return false;
    }
  }
  return true;
}

template <std::size_t Count> struct stream_seen {
  static constexpr bool compact = Count <= 64U;
  std::conditional_t<compact, std::uint64_t, std::array<bool, Count>> state{};

  [[nodiscard]] bool mark(const std::size_t slot) noexcept {
    if constexpr (compact) {
      const std::uint64_t bit = std::uint64_t{1} << slot;
      if ((state & bit) != 0U) {
        return false;
      }
      state |= bit;
      return true;
    } else {
      if (state[slot]) {
        return false;
      }
      state[slot] = true;
      return true;
    }
  }

  [[nodiscard]] bool has(const std::size_t slot) const noexcept {
    if constexpr (compact) {
      return (state & (std::uint64_t{1} << slot)) != 0U;
    } else {
      return state[slot];
    }
  }
};

template <typename Type>
inline constexpr auto field_keys_v = [] consteval {
  constexpr std::size_t count = field_layouts_v<Type>.size();
  std::array<std::string_view, count> names{};
  for (std::size_t i = 0; i < count; ++i) {
    names[i] = field_layouts_v<Type>[i].key_view();
  }
  return names;
}();

template <typename Type>
[[nodiscard]] std::size_t stream_find_field_slow(const std::string_view key,
                                                 std::size_t& expected) noexcept {
  constexpr std::size_t count = field_keys_v<Type>.size();
  constexpr std::size_t total_keys = count + alias_count_v<Type>;
  if constexpr (total_keys <= 6U) {
    if constexpr (alias_count_v<Type> == 0U) {
      for (std::size_t i = 0; i < count; ++i) {
        if (key == field_keys_v<Type>[i]) {
          expected = i + 1U;
          return i;
        }
      }
    } else {
      for (const auto& entry : decode_keys_v<Type>) {
        if (key == entry.key) {
          expected = entry.slot + 1U;
          return entry.slot;
        }
      }
    }
    return count;
  } else {
    static constexpr auto table = [] consteval {
      name_lookup<std::size_t, total_keys> index{};
      if constexpr (alias_count_v<Type> == 0U) {
        for (std::size_t i = 0; i < count; ++i) {
          index.insert(field_keys_v<Type>[i], i);
        }
      } else {
        for (const auto& entry : decode_keys_v<Type>) {
          index.insert(entry.key, entry.slot);
        }
      }
      return index;
    }();
    if (const auto found = table.find(key)) {
      expected = *found + 1U;
      return *found;
    }
    return count;
  }
}

template <typename Type>
[[nodiscard]] std::size_t stream_find_field(const std::string_view key,
                                            std::size_t& expected) noexcept {
  constexpr auto& keys = field_keys_v<Type>;
  if (expected < keys.size()) [[likely]] {
    if (key == keys[expected]) [[likely]] {
      return expected++;
    }
  }
  return stream_find_field_slow<Type>(key, expected);
}

template <bool ValidateAfter, std::meta::info Member, typename Value>
[[nodiscard]] bool stream_read_member_body(Value& target, json_scanner& scanner,
                                           std::string& scratch) {
  constexpr auto kind = kind_of(^^Value);
  constexpr auto limit = input_limit_v<Member>;
  constexpr bool bounded = limit.size.max != std::numeric_limits<std::size_t>::max();
  if constexpr (kind == value_kind::sequence && bounded) {
    return stream_read_sequence<ValidateAfter>(target, scanner, scratch,
                                               limit.size.max) &&
           stream_accepts_member<Member>(target);
  } else if constexpr (kind == value_kind::map && bounded) {
    return stream_read_map<ValidateAfter>(target, scanner, scratch, limit.size.max) &&
           stream_accepts_member<Member>(target);
  } else {
    return stream_read_value<ValidateAfter>(target, scanner, scratch) &&
           stream_accepts_member<Member>(target);
  }
}

template <bool ValidateAfter, std::meta::info Member, typename Value>
[[nodiscard]] bool stream_read_member_value(Value& target, json_scanner& scanner,
                                            std::string& scratch) {
  constexpr auto kind = kind_of(^^Value);
  if constexpr (kind == value_kind::floating && has_member_constraints_v<Member>) {
    return stream_read_constrained_float<Member>(target, scanner);
  } else if constexpr (kind == value_kind::optional) {
    if (scanner.peek() == 'n') {
      if (!scanner.consume_null()) {
        return false;
      }
      target.reset();
      return true;
    }
    return stream_read_member_value<ValidateAfter, Member>(target.emplace(), scanner,
                                                           scratch);
  } else if constexpr (kind == value_kind::indirect) {
    if (target.valueless_after_move()) {
      target = Value();
    }
    return stream_read_member_value<ValidateAfter, Member>(*target, scanner, scratch);
  } else {
    return stream_read_member_body<ValidateAfter, Member>(target, scanner, scratch);
  }
}

template <bool ValidateAfter, field_layout Field, typename Type>
[[nodiscard]] bool stream_read_field(Type& object, json_scanner& scanner,
                                     std::string& scratch) {
  auto& owner = declaring_object<Field.path, Field.depth>(object);
  auto& target = owner.[:Field.member:];
  using Target = std::remove_cvref_t<decltype(target)>;
  using Value = std::remove_cvref_t<typename[:value_type_of(Field.member):]>;
  constexpr auto checks = input_checks(Field.member);
  if constexpr (std::same_as<Target, Value>) {
    constexpr bool fresh = Field.depth == 0U && (Field.required || Field.omit_null);
    if constexpr (!fresh && needs_fresh_target<Value>()) {
      target = Value();
    }
    return stream_read_member_value<ValidateAfter, checks>(target, scanner, scratch);
  } else {
    return stream_read_member_value<ValidateAfter, checks>(target.emplace(), scanner,
                                                           scratch);
  }
}

template <bool ValidateAfter, typename Type, std::size_t Slot>
[[nodiscard]] bool stream_read_slot(Type& object, json_scanner& scanner,
                                    std::string& scratch) {
  return stream_read_field<ValidateAfter, field_layouts_v<Type>[Slot]>(object, scanner,
                                                                       scratch);
}

template <bool ValidateAfter, typename Type>
[[nodiscard]] bool stream_dispatch_slot(Type& object, const std::size_t slot,
                                        json_scanner& scanner, std::string& scratch) {
  constexpr std::size_t count = field_layouts_v<Type>.size();
  if constexpr (count == 0U) {
    return false;
  } else if constexpr (count <= 4U) {
    bool ok = false;
    [[maybe_unused]] std::size_t idx = 0;
    template for (constexpr field_layout field : field_layouts_v<Type>) {
      if (slot == idx) {
        ok = stream_read_field<ValidateAfter, field>(object, scanner, scratch);
      }
      ++idx;
    }
    return ok;
  } else {
    using reader_fn = bool (*)(Type&, json_scanner&, std::string&);
    static constexpr auto table = []<std::size_t... I>(
                                      std::index_sequence<I...>) consteval {
      return std::array<reader_fn, count>{&stream_read_slot<ValidateAfter, Type, I>...};
    }(std::make_index_sequence<count>{});
    return table[slot](object, scanner, scratch);
  }
}

template <typename Type, std::size_t DeclaredIndex>
[[nodiscard]] bool stream_has_later_defaulted(
    const stream_seen<field_layouts_v<Type>.size()>& seen) noexcept {
  template for (constexpr std::meta::info later : declared_members_v<Type>) {
    if constexpr (is_defaulted_argument(later)) {
      constexpr std::size_t lp = field_position_v<Type, later>;
      if constexpr (field_layouts_v<Type>[lp].declared_index > DeclaredIndex) {
        if (seen.has(lp)) {
          return true;
        }
      }
    }
  }
  return false;
}

template <bool ValidateAfter, typename Type>
[[nodiscard]] bool stream_finish_object(
    [[maybe_unused]] Type& object,
    [[maybe_unused]] const stream_seen<field_layouts_v<Type>.size()>& seen) {
  constexpr std::size_t count = field_layouts_v<Type>.size();
  if constexpr (count == 0U) {
    return true;
  } else {
    if constexpr (count <= 64U) {
      constexpr std::uint64_t required_mask = [] consteval {
        std::uint64_t mask = 0;
        for (std::size_t i = 0; i < field_layouts_v<Type>.size(); ++i) {
          if (field_layouts_v<Type>[i].required) {
            mask |= std::uint64_t{1} << i;
          }
        }
        return mask;
      }();
      if ((seen.state & required_mask) != required_mask) [[unlikely]] {
        return false;
      }
    }
    std::size_t idx = 0;
    template for (constexpr field_layout field : field_layouts_v<Type>) {
      if (!seen.has(idx)) {
        if constexpr (is_defaulted_argument(field.member)) {
          if (stream_has_later_defaulted<Type, field.declared_index>(seen)) {
            return false;
          }
        }
        if constexpr (field.required) {
          return false;
        } else if constexpr (field.omit_null) {
          declaring_object<field.path, field.depth>(object).[:field.member:].reset();
        } else if constexpr (ValidateAfter && member_has_checks_v<field.member>) {
          return false;
        }
      }
      ++idx;
    }
    return true;
  }
}

template <bool ValidateAfter, typename Type, bool Tagged>
[[nodiscard]] bool
stream_read_object_entry(Type& object, json_scanner& scanner, std::string& scratch,
                         stream_seen<field_layouts_v<Type>.size()>& seen,
                         std::size_t& expected, bool& tag_seen) {
  std::string_view key{};
  if (!scanner.next_key(key, scratch)) {
    return false;
  }
  if constexpr (Tagged) {
    if (key == tag_key_of(^^Type)) {
      std::string_view tag_val{};
      if (tag_seen || !scanner.consume_string_view(tag_val, scratch) ||
          tag_val != *tag_of(^^Type)) {
        return false;
      }
      tag_seen = true;
      return true;
    }
  }
  constexpr std::size_t count = field_layouts_v<Type>.size();
  const std::size_t slot = stream_find_field<Type>(key, expected);
  if (slot == count) [[unlikely]] {
    if constexpr (!ignores_unknown(^^Type)) {
      return false;
    }
    return scanner.skip_value();
  }
  if constexpr (ValidateAfter && alias_count_v<Type> != 0U) {
    // Fall back when an alias spelling is used so validator diagnostics report it.
    if (key != field_keys_v<Type>[slot]) {
      return false;
    }
  }
  return seen.mark(slot) &&
         stream_dispatch_slot<ValidateAfter>(object, slot, scanner, scratch);
}

template <bool ValidateAfter, typename Type, bool Tagged, bool RequireTag = Tagged>
[[nodiscard]] bool
stream_read_object_tail(Type& object, json_scanner& scanner, std::string& scratch,
                        stream_seen<field_layouts_v<Type>.size()>& seen,
                        std::size_t expected, bool tag_seen) {
  bool done = false;
  while (!done) {
    if (!stream_read_object_entry<ValidateAfter, Type, Tagged>(
            object, scanner, scratch, seen, expected, tag_seen) ||
        !scanner.after_object_value(done)) {
      return false;
    }
  }
  if constexpr (RequireTag) {
    if (!tag_seen) {
      return false;
    }
  }
  return stream_finish_object<ValidateAfter>(object, seen);
}

template <bool ValidateAfter, typename Type, bool Tagged>
[[nodiscard]] bool stream_read_object(Type& object, json_scanner& scanner,
                                      std::string& scratch) {
  bool empty = false;
  if (!scanner.begin_object(empty)) {
    return false;
  }
  stream_seen<field_layouts_v<Type>.size()> seen{};
  if (empty) {
    if constexpr (Tagged) {
      return false;
    } else {
      return stream_finish_object<ValidateAfter>(object, seen);
    }
  }
  return stream_read_object_tail<ValidateAfter, Type, Tagged>(object, scanner, scratch,
                                                              seen, 0U, false);
}

template <bool ValidateAfter, typename Variant, std::meta::info Alternative>
[[nodiscard]] bool stream_read_alternative(Variant& target, json_scanner& scanner,
                                           std::string& scratch) {
  using Type = typename[:Alternative:];
  if constexpr (alternative_kind_of(Alternative) == alternative_kind::null) {
    if (!scanner.consume_null()) {
      return false;
    }
    target.template emplace<Type>();
    return true;
  } else if constexpr (is_tagged_alternative(Alternative)) {
    return stream_read_object<ValidateAfter, Type, true>(
        target.template emplace<Type>(), scanner, scratch);
  } else {
    return stream_read_value<ValidateAfter>(target.template emplace<Type>(), scanner,
                                            scratch);
  }
}

template <bool ValidateAfter, typename Variant, std::meta::info Alternative>
[[nodiscard]] bool stream_read_tagged_after_tag(Variant& target, json_scanner& scanner,
                                                std::string& scratch, const bool done) {
  using Type = typename[:Alternative:];
  auto& object = target.template emplace<Type>();
  stream_seen<field_layouts_v<Type>.size()> seen{};
  if (done) {
    return stream_finish_object<ValidateAfter>(object, seen);
  }
  return stream_read_object_tail<ValidateAfter, Type, true>(object, scanner, scratch,
                                                            seen, 0U, true);
}

template <bool ValidateAfter, typename Variant, std::meta::info Alternative>
[[nodiscard]] bool stream_read_tagged_from_slot(Variant& target, const std::size_t slot,
                                                json_scanner& scanner,
                                                std::string& scratch) {
  using Type = typename[:Alternative:];
  constexpr bool require_tag = Alternative != default_alternative_of(^^Variant);
  auto& object = target.template emplace<Type>();
  stream_seen<field_layouts_v<Type>.size()> seen{};
  bool done = false;
  if (!seen.mark(slot) ||
      !stream_dispatch_slot<ValidateAfter>(object, slot, scanner, scratch) ||
      !scanner.after_object_value(done)) {
    return false;
  }
  if (done) {
    if constexpr (require_tag) {
      return false;
    } else {
      return stream_finish_object<ValidateAfter>(object, seen);
    }
  }
  return stream_read_object_tail<ValidateAfter, Type, true, require_tag>(
      object, scanner, scratch, seen, slot + 1U, false);
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_dispatch_tagged(Variant& target, const std::string_view tag,
                                          json_scanner& scanner, std::string& scratch) {
  if constexpr (alternatives_v<Variant>.size() <= 16U) {
    template for (constexpr std::meta::info alt : alternatives_v<Variant>) {
      if constexpr (is_tagged_alternative(alt)) {
        if (tag == *tag_of(alt)) {
          return stream_read_alternative<ValidateAfter, Variant, alt>(target, scanner,
                                                                      scratch);
        }
      }
    }
    return false;
  } else {
    using reader = bool (*)(Variant&, json_scanner&, std::string&);
    static constexpr auto table = [] consteval {
      name_lookup<reader, alternatives_v<Variant>.size()> index{};
      template for (constexpr std::meta::info alt : alternatives_v<Variant>) {
        if constexpr (is_tagged_alternative(alt)) {
          index.insert(*tag_of(alt),
                       &stream_read_alternative<ValidateAfter, Variant, alt>);
        }
      }
      return index;
    }();
    if (const auto fn = table.find(tag)) {
      return (*fn)(target, scanner, scratch);
    }
    return false;
  }
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_dispatch_after_tag(Variant& target,
                                             const std::string_view tag,
                                             json_scanner& scanner,
                                             std::string& scratch, const bool done) {
  if constexpr (alternatives_v<Variant>.size() <= 16U) {
    template for (constexpr std::meta::info alt : alternatives_v<Variant>) {
      if constexpr (is_tagged_alternative(alt)) {
        if (tag == *tag_of(alt)) {
          return stream_read_tagged_after_tag<ValidateAfter, Variant, alt>(
              target, scanner, scratch, done);
        }
      }
    }
    return false;
  } else {
    using reader = bool (*)(Variant&, json_scanner&, std::string&, bool);
    static constexpr auto table = [] consteval {
      name_lookup<reader, alternatives_v<Variant>.size()> index{};
      template for (constexpr std::meta::info alt : alternatives_v<Variant>) {
        if constexpr (is_tagged_alternative(alt)) {
          index.insert(*tag_of(alt),
                       &stream_read_tagged_after_tag<ValidateAfter, Variant, alt>);
        }
      }
      return index;
    }();
    if (const auto fn = table.find(tag)) {
      return (*fn)(target, scanner, scratch, done);
    }
    return false;
  }
}

// Unique first-key check: if `key` belongs to only one tagged alternative in `Variant`,
// decode that alternative in one pass without pre-scanning to the tag key.
template <typename Variant, std::meta::info Candidate>
consteval bool is_unique_variant_key(const std::string_view key) {
  for (const auto alt : alternatives_of(^^Variant)) {
    if (alt == Candidate || alternative_kind_of(alt) != alternative_kind::object) {
      continue;
    }
    if (ignores_unknown(alt)) {
      return false;
    }
    for (const auto& field : fields_of(alt)) {
      if (field.key_view() == key) {
        return false;
      }
      for (const auto ann : std::meta::annotations_of(field.member)) {
        if (annotation_matches(ann, ^^alias) && annotation_text(ann) == key) {
          return false;
        }
      }
    }
  }
  return true;
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_try_unique_first_key(Variant& target,
                                               const std::string_view key,
                                               json_scanner& scanner,
                                               std::string& scratch, bool& matched) {
  if constexpr (alternatives_v<Variant>.size() <= 8U) {
    template for (constexpr std::meta::info alt : alternatives_v<Variant>) {
      if constexpr (is_tagged_alternative(alt)) {
        using Alt = typename[:alt:];
        constexpr auto first_key = field_layouts_v<Alt>.empty()
                                       ? std::string_view{}
                                       : field_layouts_v<Alt>[0].key_view();
        if constexpr (!field_layouts_v<Alt>.empty() &&
                      is_unique_variant_key<Variant, alt>(first_key)) {
          if (key == first_key) {
            matched = true;
            return stream_read_tagged_from_slot<ValidateAfter, Variant, alt>(
                target, 0U, scanner, scratch);
          }
        }
      }
    }
  }
  return false;
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool
stream_read_tagged_scan_rest(Variant& target, const json_scanner::state saved,
                             json_scanner& scanner, std::string& scratch) {
  constexpr std::string_view tag_key =
      tag_key_of(kind_alternative_v<Variant, alternative_kind::object>);
  constexpr std::meta::info without_tag = default_alternative_of(^^Variant);
  bool done = false;
  if (!scanner.skip_value() || !scanner.after_object_value(done)) {
    return false;
  }
  std::string_view tag{};
  bool found_tag = false;
  while (!done) {
    std::string_view key{};
    if (!scanner.next_key(key, scratch)) {
      return false;
    }
    if (key == tag_key) {
      if (!scanner.consume_string_view(tag, scratch)) {
        return false;
      }
      found_tag = true;
      break;
    }
    if (!scanner.skip_value() || !scanner.after_object_value(done)) {
      return false;
    }
  }
  if (!found_tag) {
    if constexpr (without_tag != std::meta::info{}) {
      using DefaultType = typename[:without_tag:];
      scanner.restore(saved);
      return stream_read_object<ValidateAfter, DefaultType, false>(
          target.template emplace<DefaultType>(), scanner, scratch);
    }
    return false;
  }
  std::string owned_tag{};
  if (!tag.empty() && tag.data() == scratch.data()) [[unlikely]] {
    owned_tag.assign(tag);
    tag = owned_tag;
  }
  scanner.restore(saved);
  return stream_dispatch_tagged<ValidateAfter>(target, tag, scanner, scratch);
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_read_tagged_variant(Variant& target, json_scanner& scanner,
                                              std::string& scratch) {
  const auto saved = scanner.save();
  bool empty = false;
  if (!scanner.begin_object(empty)) {
    return false;
  }
  constexpr std::string_view tag_key =
      tag_key_of(kind_alternative_v<Variant, alternative_kind::object>);
  constexpr std::meta::info without_tag = default_alternative_of(^^Variant);
  if (empty) {
    if constexpr (without_tag != std::meta::info{}) {
      using DefaultType = typename[:without_tag:];
      scanner.restore(saved);
      return stream_read_object<ValidateAfter, DefaultType, false>(
          target.template emplace<DefaultType>(), scanner, scratch);
    }
    return false;
  }
  std::string_view key{};
  if (!scanner.next_key(key, scratch)) {
    return false;
  }
  if (key == tag_key) {
    std::string_view tag{};
    bool done = false;
    if (!scanner.consume_string_view(tag, scratch) ||
        !scanner.after_object_value(done)) {
      return false;
    }
    std::string owned_tag{};
    if (!tag.empty() && tag.data() == scratch.data()) [[unlikely]] {
      owned_tag.assign(tag);
      tag = owned_tag;
    }
    return stream_dispatch_after_tag<ValidateAfter>(target, tag, scanner, scratch,
                                                    done);
  }
  bool matched = false;
  const bool ok = stream_try_unique_first_key<ValidateAfter>(target, key, scanner,
                                                             scratch, matched);
  if (matched) [[likely]] {
    return ok;
  }
  return stream_read_tagged_scan_rest<ValidateAfter>(target, saved, scanner, scratch);
}

template <bool ValidateAfter, typename Variant, alternative_kind Kind>
[[nodiscard]] bool stream_read_kind(Variant& target, json_scanner& scanner,
                                    std::string& scratch) {
  constexpr std::meta::info alt = kind_alternative_v<Variant, Kind>;
  if constexpr (!has_kind_v<Variant, Kind>) {
    return false;
  } else if constexpr (is_tagged_alternative(alt)) {
    return stream_read_tagged_variant<ValidateAfter>(target, scanner, scratch);
  } else {
    return stream_read_alternative<ValidateAfter, Variant, alt>(target, scanner,
                                                                scratch);
  }
}

template <typename Integer>
[[nodiscard]] bool stream_token_fits_integer(json_scanner& scanner) noexcept {
  if (scanner.peek() == '-') {
    std::int64_t parsed = 0;
    return scanner.consume_int64(parsed) && holds_integer_value<Integer>(parsed);
  }
  std::uint64_t parsed = 0;
  return scanner.consume_uint64(parsed) && holds_integer_value<Integer>(parsed);
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_read_numeric_variant(Variant& target, json_scanner& scanner,
                                               std::string& scratch) {
  using enum alternative_kind;
  if constexpr (has_kind_v<Variant, integer> && has_kind_v<Variant, number>) {
    using Integer =
        typename[:unwrap_transparent(kind_alternative_v<Variant, integer>):];
    const auto saved = scanner.save();
    const bool fits = stream_token_fits_integer<Integer>(scanner);
    scanner.restore(saved);
    if (fits) {
      return stream_read_kind<ValidateAfter, Variant, integer>(target, scanner,
                                                               scratch);
    }
    return stream_read_kind<ValidateAfter, Variant, number>(target, scanner, scratch);
  } else if constexpr (has_kind_v<Variant, integer>) {
    return stream_read_kind<ValidateAfter, Variant, integer>(target, scanner, scratch);
  } else {
    return stream_read_kind<ValidateAfter, Variant, number>(target, scanner, scratch);
  }
}

template <bool ValidateAfter, typename Variant>
[[nodiscard]] bool stream_read_variant(Variant& target, json_scanner& scanner,
                                       std::string& scratch) {
  using enum alternative_kind;
  const char lead = scanner.peek();
  if (lead == '-' || (lead >= '0' && lead <= '9')) {
    return stream_read_numeric_variant<ValidateAfter>(target, scanner, scratch);
  }
  switch (lead) {
  case 'n':
    return stream_read_kind<ValidateAfter, Variant, null>(target, scanner, scratch);
  case 't':
  case 'f':
    return stream_read_kind<ValidateAfter, Variant, boolean>(target, scanner, scratch);
  case '"':
    return stream_read_kind<ValidateAfter, Variant, string>(target, scanner, scratch);
  case '[':
    return stream_read_kind<ValidateAfter, Variant, array>(target, scanner, scratch);
  case '{':
    return stream_read_kind<ValidateAfter, Variant, object>(target, scanner, scratch);
  default:
    return false;
  }
}

template <bool ValidateAfter, typename Type>
bool stream_read_value(Type& target, json_scanner& scanner, std::string& scratch) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind <= value_kind::enumeration) {
    return stream_read_leaf(target, scanner, scratch);
  } else if constexpr (kind == value_kind::optional) {
    if (scanner.peek() == 'n') {
      if (!scanner.consume_null()) {
        return false;
      }
      target.reset();
      return true;
    }
    return stream_read_value<ValidateAfter>(target.emplace(), scanner, scratch);
  } else if constexpr (kind == value_kind::indirect) {
    if (target.valueless_after_move()) {
      target = Type();
    }
    return stream_read_value<ValidateAfter>(*target, scanner, scratch);
  } else if constexpr (kind == value_kind::sequence) {
    return stream_read_sequence<ValidateAfter>(target, scanner, scratch);
  } else if constexpr (kind == value_kind::tuple) {
    return stream_read_tuple<ValidateAfter>(
        target, scanner, scratch, std::make_index_sequence<std::tuple_size_v<Type>>{});
  } else if constexpr (kind == value_kind::map) {
    return stream_read_map<ValidateAfter>(target, scanner, scratch);
  } else if constexpr (kind == value_kind::variant) {
    return stream_read_variant<ValidateAfter>(target, scanner, scratch);
  } else if constexpr (kind == value_kind::transparent) {
    constexpr std::meta::info member = transparent_member_of(^^Type);
    using Inner = std::remove_cv_t<typename[:value_type_of(member):]>;
    if constexpr (std::meta::has_default_member_initializer(member) &&
                  needs_fresh_target<Inner>()) {
      target.[:member:] = Inner();
    }
    return stream_read_member_value<ValidateAfter, member>(target.[:member:], scanner,
                                                                            scratch);
  } else {
    return stream_read_object<ValidateAfter, Type, false>(target, scanner, scratch);
  }
}

template <typename Type>
[[nodiscard]] bool stream_decode_into(Type& target, const std::string_view text) {
  json_scanner scanner{text};
  std::string scratch{};
  return stream_read_value<has_user_validators_v<Type>>(target, scanner, scratch) &&
         scanner.finish();
}

template <typename Type>
[[nodiscard]] Result<Type>
decode_text(const std::string_view text, const DecodeOptions& options = {},
            std::optional<RecoveryHandler> on_recovery = {}) {
  if constexpr (can_stream_decode_v<Type>) {
    if (!on_recovery && can_stream_options(options)) {
      Result<Type> result{std::in_place};
      if (stream_decode_into(*result, text)) [[likely]] {
        if constexpr (has_user_validators_v<Type>) {
          if (auto status = validate_root(*result); !status) [[unlikely]] {
            return Result<Type>{std::unexpect, std::move(status).error()};
          }
        }
        return result;
      }
    }
  }
  json_input input;
  const auto root = input.parse(text);
  if (!root) {
    return Result<Type>{
        std::unexpect, invalid_json_error("JSON text is not valid JSON", root.error())};
  }
  return decode<Type>(*root, options, on_recovery);
}

} // namespace schemacpp::detail
