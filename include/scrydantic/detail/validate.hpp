#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <expected>
#include <meta>
#include <scrydantic/detail/checks.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/failure.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Runtime constraint/validator check for program-built values, matching decode() order.
// Skipped for types without checks (has_checks_v) and depths > max_json_depth.
namespace scrydantic::detail {

template <typename Type>
[[nodiscard]] bool validate_value(const Type& value, const decode_cursor& here,
                                  std::size_t depth);

template <typename Root, std::meta::info Member, typename Owner>
[[nodiscard]] bool validate_member(const Owner& object, const decode_cursor& parent,
                                   const std::size_t depth) {
  constexpr field_layout field = field_layouts_v<Root>[field_position_v<Root, Member>];
  constexpr std::string_view key = field.key_view();
  const decode_cursor here = parent.member(key);
  const auto& value = object.[:Member:];
  if (!validate_value(value, here, depth)) {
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

// After a class normalizer, `defaulted` marks the members, by field position,
// that the input left out. They hold program values, so they are checked like
// initializers: only with validate_defaults, with issues marked from_default.
template <typename Root, typename Owner>
[[nodiscard]] bool validate_object(const Owner& object, const decode_cursor& here,
                                   const std::size_t depth, bool extra_valid = true,
                                   const std::span<const bool> defaulted = {}) {
  if constexpr (std::same_as<Root, Owner> && has_extra_v<Root>) {
    using Map = std::remove_cvref_t<decltype(extra_store(object))>;
    if constexpr (has_checks_v<Map>) {
      extra_valid = validate_map(extra_store(object), here, depth);
    }
  }
  bool valid = !has_extra_v<Owner> || extra_valid;
  template for (constexpr std::meta::info member : declared_members_v<Owner>) {
    if (here.stopped()) {
      return false;
    }
    if constexpr (is_flattened(member)) {
      if (!validate_object<Root>(object.[:member:], here, depth, extra_valid,
                                 defaulted)) {
        valid = false;
      }
    } else if (!defaulted.empty() && defaulted[field_position_v<Root, member>]) {
      if (!here.check_default(
              [&] { return validate_member<Root, member>(object, here, depth); })) {
        valid = false;
      }
    } else if (!validate_member<Root, member>(object, here, depth)) {
      valid = false;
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
  if (!validate_value(inner, here, depth)) {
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
  } else if (depth == max_json_depth) {
    // Remaining checked types are JSON arrays or objects.
    return true;
  } else if constexpr (kind == value_kind::sequence || kind == value_kind::tuple) {
    return validate_sequence(value, here, depth + 1);
  } else if constexpr (kind == value_kind::map) {
    return validate_map(value, here, depth + 1);
  } else {
    return validate_object<Type>(value, here, depth + 1);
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

} // namespace scrydantic::detail
