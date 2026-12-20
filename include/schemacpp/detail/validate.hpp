#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <expected>
#include <limits>
#include <meta>
#include <ranges>
#include <schemacpp/detail/checks.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Runtime constraint/validator check for program-built values, matching decode() order.
// Skipped for types without checks (has_checks_v) and depths > max_json_depth.
namespace schemacpp::detail {

template <typename Type>
[[nodiscard]] bool validate_value(const Type& value, const decode_cursor& here,
                                  std::size_t depth);

// A maximum on items or properties that decoding checks before reading the
// elements of a JSON array or object.
struct input_limit {
  checked_size size{.max = std::numeric_limits<std::size_t>::max()};
  JsonKind kind{};
  std::string_view kind_reason{};
};

template <std::meta::info Member>
inline constexpr input_limit input_limit_v = [] consteval {
  if constexpr (Member != std::meta::info{}) {
    for (const auto constraint : checked_constraints_v<Member>) {
      if (annotation_matches(constraint, ^^properties)) {
        return input_limit{.size = checked_size_of(constraint),
                           .kind = JsonKind::object,
                           .kind_reason = "must be an object"};
      }
      if (annotation_matches(constraint, ^^items)) {
        return input_limit{.size = checked_size_of(constraint),
                           .kind = JsonKind::array,
                           .kind_reason = "must be an array"};
      }
    }
  }
  return input_limit{};
}();

// Report an oversized collection before its elements, in the order decoding
// does, so that validate and decode describe one value with the same issues.
template <std::meta::info Member, typename Value>
[[nodiscard]] bool within_input_limit(const Value& value, const decode_cursor& here) {
  constexpr auto limit = input_limit_v<Member>;
  if constexpr (limit.size.max == std::numeric_limits<std::size_t>::max()) {
    return true;
  } else if constexpr (kind_of(^^Value) == value_kind::optional) {
    return !value || within_input_limit<Member>(*value, here);
  } else if constexpr (kind_of(^^Value) == value_kind::indirect) {
    return value.valueless_after_move() || within_input_limit<Member>(*value, here);
  } else {
    if (std::ranges::size(value) > limit.size.max) {
      here.report(IssueKind::violated_constraint, limit.size.max_reason);
      return false;
    }
    return true;
  }
}

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool validate_member(const Owner& object, const decode_cursor& parent,
                                   const std::size_t depth) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  constexpr std::string_view key = field.key_view();
  const decode_cursor here = parent.member(key);
  const auto& value = object.[:Member:];
  if (!within_input_limit<Member>(value, here) || !validate_value(value, here, depth)) {
    return false;
  }
  if constexpr (!checked_constraints_v<Member>.empty() ||
                !validators_v<Member>.empty()) {
    return accepts_member<Member>(value, no_json{}, here);
  } else {
    return true;
  }
}

template <typename Map>
[[nodiscard]] bool validate_map(const Map& values, const decode_cursor& here,
                                std::size_t depth);

template <std::meta::info Member>
inline constexpr bool member_has_checks_v =
    !checked_constraints_v<Member>.empty() || !validators_v<Member>.empty() ||
    has_checks_v<std::remove_cv_t<typename[:value_type_of(Member):]>>;

template <typename Root, typename Owner>
[[nodiscard]] bool validate_object(const Owner& object, const decode_cursor& here,
                                   std::size_t depth, bool extra_valid = true,
                                   std::span<const bool> defaulted = {});

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool
validate_object_member(const Owner& object, const decode_cursor& here,
                       const std::size_t depth, const bool extra_valid,
                       const std::span<const bool> defaulted) {
  if constexpr (is_flattened(Member)) {
    return validate_object<Root>(object.[:Member:], here, depth, extra_valid,
                                                  defaulted);
  } else if (!defaulted.empty() && defaulted[field_position_v<Root, Member>]) {
    return here.check_default(
        [&] { return validate_member<Root, Member>(object, here, depth); });
  } else {
    return validate_member<Root, Member>(object, here, depth);
  }
}

// After a class normalizer, `defaulted` marks the members, by field position,
// that the input left out. They hold program values, so they are checked like
// initializers: only with validate_defaults, with issues marked from_default.
template <typename Root, typename Owner>
[[nodiscard]] bool validate_object(const Owner& object, const decode_cursor& here,
                                   const std::size_t depth, bool extra_valid,
                                   const std::span<const bool> defaulted) {
  if constexpr (std::same_as<Root, Owner> && has_extra_v<Root>) {
    using Map = std::remove_cvref_t<decltype(extra_store(object))>;
    if constexpr (has_checks_v<Map>) {
      extra_valid = validate_map(extra_store(object), here, depth);
    }
  }
  bool valid = !has_extra_v<Owner> || extra_valid;
  template for (constexpr std::meta::info member : declared_members_v<Owner>) {
    constexpr bool active =
        is_flattened(member)
            ? has_checks_v<std::remove_cv_t<typename[:std::meta::type_of(member):]>>
            : member_has_checks_v<member>;
    if constexpr (active) {
      if (here.stopped()) {
        return false;
      }
      if (!validate_object_member<Root, member>(object, here, depth, extra_valid,
                                                defaulted)) {
        valid = false;
      }
    }
  }
  return valid && passes_checks<^^Owner>(object, here);
}

template <typename Sequence>
[[nodiscard]] bool validate_sequence(const Sequence& values, const decode_cursor& here,
                                     const std::size_t depth) {
  bool valid = true;
  visit_positions(values, [&](const auto& item, const std::size_t index) {
    if (!validate_value(item, here.element(index), depth)) {
      valid = false;
    }
    return !here.stopped();
  });
  return valid;
}

// Checks entries in canonical key order (outlived by map).
template <typename Map>
[[nodiscard]] bool validate_map(const Map& values, const decode_cursor& here,
                                const std::size_t depth) {
  bool valid = true;
  for (const auto& [key, mapped] : ordered_entries(values)) {
    if (here.stopped()) {
      break;
    }
    if (!validate_value(mapped, here.entry(key), depth)) {
      valid = false;
    }
  }
  return valid;
}

template <typename Type>
[[nodiscard]] bool validate_transparent(const Type& value, const decode_cursor& here,
                                        const std::size_t depth) {
  constexpr std::meta::info member = transparent_member_of(^^Type);
  const auto& inner = value.[:member:];
  if (!within_input_limit<member>(inner, here) || !validate_value(inner, here, depth)) {
    return false;
  }
  if constexpr (!checked_constraints_v<member>.empty() ||
                !validators_v<member>.empty()) {
    if (!accepts_member<member>(inner, no_json{}, here)) {
      return false;
    }
  }
  return passes_checks<^^Type>(value, here);
}

template <bool Object>
[[nodiscard]] bool validate_raw_json(const std::string_view text,
                                     const decode_cursor& here) {
  if (!is_valid_json(text)) {
    here.report(IssueKind::invalid_json, "is not valid JSON");
    return false;
  }
  const auto first = text.find_first_not_of(" \t\n\r");
  if (first == std::string_view::npos || text[first] != (Object ? '{' : '[')) {
    here.report(IssueKind::wrong_type,
                Object ? "must be an object" : "must be an array");
    return false;
  }
  return true;
}

template <typename Type>
[[nodiscard]] bool validate_container(const Type& value, const decode_cursor& here,
                                      const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if (depth == max_json_depth) {
    return true;
  }
  if constexpr (kind == value_kind::sequence || kind == value_kind::tuple) {
    return validate_sequence(value, here, depth + 1);
  } else if constexpr (kind == value_kind::map) {
    return validate_map(value, here, depth + 1);
  } else {
    return validate_object<Type>(value, here, depth + 1);
  }
}

// Parameters are unused when !has_checks_v<Type>.
template <typename Type>
bool validate_value([[maybe_unused]] const Type& value,
                    [[maybe_unused]] const decode_cursor& here,
                    [[maybe_unused]] const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (!has_checks_v<Type>) {
    return true;
  } else if constexpr (kind == value_kind::optional) {
    return !value.has_value() || validate_value(*value, here, depth);
  } else if constexpr (kind == value_kind::indirect) {
    return value.valueless_after_move() || validate_value(*value, here, depth);
  } else if constexpr (is_typed_json(kind)) {
    return validate_raw_json<kind == value_kind::json_object>(value.text, here);
  } else if constexpr (kind == value_kind::adapted) {
    auto wire = adapter<Type>::to_wire(value);
    if (!wire) {
      here.reject(wire.error());
      return false;
    }
    return validate_value(*wire, here, depth);
  } else if constexpr (kind == value_kind::transparent) {
    return validate_transparent(value, here, depth);
  } else if constexpr (kind == value_kind::variant) {
    // Variant shares its alternative's object depth; tag is not checked.
    return value.valueless_by_exception() ||
           std::visit(
               [&here, depth](const auto& alternative) {
                 return validate_value(alternative, here, depth);
               },
               value);
  } else {
    return validate_container(value, here, depth);
  }
}

template <typename Type> [[nodiscard]] Status validate_root(const Type& value) {
  if constexpr (has_checks_v<Type>) {
    decode_report report{};
    if (!validate_value(value, decode_cursor{report}, 0)) {
      return std::unexpected(decode_error(std::move(report)));
    }
  }
  return {};
}

} // namespace schemacpp::detail
