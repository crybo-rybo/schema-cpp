#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <meta>
#include <optional>
#include <schemacpp/detail/checks.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Constexpr default-value JSON writer; omits "default" if encode() parity is unsure.
namespace schemacpp::detail {

template <typename Type>
consteval bool append_default(std::string& output, const Type& value,
                              std::size_t depth);

consteval std::size_t significant_digits(const double magnitude) {
  const auto digits = shortest_decimal(magnitude).digits;
  return digits.find_last_not_of('0') + 1U;
}

// Matches encode(): doubles < 2^53 or >= 2^64 (std::to_chars integer cutoff in [2^53,
// 2^64)), and floats with <= 6 (digits10) significant digits (same shortest decimal).
template <std::floating_point Float>
consteval bool spells_as_encoded(const double number) {
  const double magnitude = number < 0.0 ? -number : number;
  if (magnitude == 0.0) {
    return true;
  }
  if (std::same_as<Float, float>) {
    return magnitude >= static_cast<double>(std::numeric_limits<float>::min()) &&
           significant_digits(magnitude) <=
               static_cast<std::size_t>(std::numeric_limits<float>::digits10);
  }
  return magnitude < 0x1p53 || magnitude >= 0x1p64;
}

template <std::floating_point Float>
consteval bool append_default_number(std::string& output, const Float value) {
  const double number = value;
  if (!is_finite(number) || !spells_as_encoded<Float>(number)) {
    return false;
  }
  append_canonical_double(output, number);
  return true;
}

template <typename Enum>
consteval bool append_default_enumerator(std::string& output, const Enum value) {
  const std::string_view name = find_enumerator_name<Enum>(value);
  if (name.empty()) {
    return false;
  }
  append_json_string(output, name);
  return is_utf8(name);
}

template <typename Sequence>
consteval bool append_default_sequence(std::string& output, const Sequence& value,
                                       const std::size_t depth) {
  if (depth == max_json_depth) {
    return false;
  }
  output.push_back('[');
  const auto append = [&](const auto& item, const std::size_t index) {
    if (index != 0) {
      output.push_back(',');
    }
    return append_default(output, item, depth + 1);
  };
  if (!visit_positions(value, append)) {
    return false;
  }
  output.push_back(']');
  return true;
}

template <typename Map>
consteval bool append_default_map(std::string& output, const Map& value,
                                  const std::size_t depth) {
  if (depth == max_json_depth) {
    return false;
  }
  return append_map_entries(output, value,
                            [&output, depth](const auto& key, const auto& mapped) {
                              if (!is_utf8(key)) {
                                return false;
                              }
                              append_json_string(output, key);
                              output.push_back(':');
                              return append_default(output, mapped, depth + 1);
                            });
}

template <typename Type, bool Tagged>
consteval bool append_default_object(std::string& output, const Type& value,
                                     const std::size_t depth) {
  if (depth == max_json_depth) {
    return false;
  }
  return append_object_entries<Type, Tagged>(
      output, value,
      [&output, depth](std::string_view key, const auto& member) {
        if (!is_utf8(key)) {
          return false;
        }
        append_json_string(output, key);
        output.push_back(':');
        if constexpr (std::same_as<std::remove_cvref_t<decltype(member)>,
                                   std::string_view>) {
          append_json_string(output, member);
          return is_utf8(member);
        } else {
          return append_default(output, member, depth + 1);
        }
      },
      [](auto) { return false; });
}

template <typename Variant>
consteval bool append_default_variant(std::string& output, const Variant& value,
                                      const std::size_t depth) {
  template for (constexpr std::meta::info alternative : alternatives_v<Variant>) {
    using Alternative = [:alternative:];
    if (const auto* const held = std::get_if<Alternative>(&value)) {
      if constexpr (is_tagged_alternative(alternative)) {
        return append_default_object<Alternative, true>(output, *held, depth);
      } else if constexpr (std::same_as<Alternative, std::monostate>) {
        append_json_literal(output, "null");
        return true;
      } else {
        return append_default(output, *held, depth);
      }
    }
  }
  // Valueless by exception.
  return false;
}

template <typename Type>
consteval bool append_default_leaf(std::string& output, const Type& value) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::boolean) {
    append_json_literal(output, value ? "true" : "false");
    return true;
  } else if constexpr (kind == value_kind::integer) {
    append_decimal_integer(output, value);
    return true;
  } else if constexpr (kind == value_kind::floating) {
    return append_default_number(output, value);
  } else if constexpr (kind == value_kind::string) {
    append_json_string(output, value);
    return is_utf8(value);
  } else if constexpr (kind == value_kind::bytes) {
    output.push_back('"');
    append_base64(output, value);
    output.push_back('"');
    return true;
  } else if constexpr (kind == value_kind::literal) {
    output.append(literal_json_v<Type>);
    return true;
  } else if constexpr (kind == value_kind::enumeration) {
    return append_default_enumerator(output, value);
  } else {
    // Json payloads require the compiled core.
    return false;
  }
}

template <typename Type>
consteval bool append_default(std::string& output, const Type& value,
                              const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::optional) {
    if (!value.has_value()) {
      append_json_literal(output, "null");
      return true;
    }
    return append_default(output, *value, depth);
  } else if constexpr (kind == value_kind::indirect) {
    return !value.valueless_after_move() && append_default(output, *value, depth);
  } else if constexpr (kind == value_kind::sequence || kind == value_kind::tuple) {
    if constexpr (sequence_kind_of(^^Type) == sequence_kind::set) {
      // Unordered and custom sets may require sorting by their runtime JSON.
      if (!value.empty()) {
        return false;
      }
    }
    return append_default_sequence(output, value, depth);
  } else if constexpr (kind == value_kind::map) {
    return append_default_map(output, value, depth);
  } else if constexpr (kind == value_kind::variant) {
    return append_default_variant(output, value, depth);
  } else if constexpr (kind == value_kind::transparent) {
    constexpr std::meta::info member = transparent_member_of(^^Type);
    return append_default(output, value.[:member:], depth);
  } else if constexpr (kind == value_kind::aggregate) {
    return append_default_object<Type, false>(output, value, depth);
  } else {
    return append_default_leaf(output, value);
  }
}

// Value-initialized (like decode) and non-const: GCC 16 rejects constructing a const
// aggregate whose member initializer builds std::string as a write to a const object.
template <typename Owner> consteval std::vector<std::string> spelled_defaults() {
  Owner object = Owner();
  std::vector<std::string> defaults{};
  template for (constexpr std::meta::info member : declared_members_v<Owner>) {
    std::string text{};
    if constexpr (std::meta::has_default_member_initializer(member)) {
      if (!append_default(text, object.[:member:], 0)) {
        text.clear();
      }
    }
    defaults.push_back(std::move(text));
  }
  return defaults;
}

template <typename Owner>
inline constexpr bool has_any_default_v = [] consteval {
  template for (constexpr std::meta::info member : declared_members_v<Owner>) {
    if constexpr (std::meta::has_default_member_initializer(member)) {
      return true;
    }
  }
  return false;
}();

template <typename Type>
concept constant_value = requires { typename std::bool_constant<(Type(), true)>; };

template <typename Owner> consteval bool spells_defaults() {
  static_cast<void>(spelled_defaults<Owner>());
  return true;
}

template <typename Owner>
concept constant_defaults = constant_value<Owner> && requires {
  typename std::bool_constant<spells_defaults<Owner>()>;
};

template <typename Owner> consteval std::span<const static_text> static_defaults() {
  std::vector<static_text> defaults{};
  if constexpr (has_any_default_v<Owner> && constant_defaults<Owner>) {
    for (const auto& text : spelled_defaults<Owner>()) {
      const auto spelled = static_string(text);
      defaults.push_back({.data = spelled.data(), .size = spelled.size()});
    }
  }
  return std::define_static_array(defaults);
}

template <typename Owner>
inline constexpr std::span<const static_text> defaults_v = static_defaults<Owner>();

// Structural pointer+size wrapper so extract() reads all defaults of an Owner
// via a single template substitution instead of one per member.
struct default_span {
  const static_text* data{};
  std::size_t size{};
};

template <typename Owner>
inline constexpr default_span default_span_v{defaults_v<Owner>.data(),
                                             defaults_v<Owner>.size()};

consteval std::string_view default_of(const std::meta::info member) {
  if (!std::meta::has_default_member_initializer(member)) {
    return {};
  }
  const auto owner = std::meta::parent_of(member);
  const auto members = data_members_of(owner);
  const auto index =
      static_cast<std::size_t>(std::ranges::find(members, member) - members.begin());
  // Parenthesized so clang-format, which does not know `^^`, lays it out.
  const auto variable = (^^default_span_v);
  const auto span =
      std::meta::extract<default_span>(std::meta::substitute(variable, {owner}));
  if (index >= span.size) {
    return {};
  }
  return {span.data[index].data, span.data[index].size};
}

// An audit only asks for a built-in constraint's first reason. Keep the
// tests identical to typed validation without calling user validators.
struct default_check {
  std::string_view& reason;

  constexpr void report(IssueKind, std::string_view text) const { reason = text; }
};

template <std::meta::info Member, typename Value>
consteval std::string_view default_reason(const Value& value) {
  if constexpr (kind_of(^^Value) == value_kind::optional) {
    return value ? default_reason<Member>(*value) : std::string_view{};
  } else if constexpr (kind_of(^^Value) == value_kind::indirect) {
    return value.valueless_after_move() ? std::string_view{}
                                        : default_reason<Member>(*value);
  } else {
    if constexpr (std::floating_point<Value>) {
      // Non-finite values have no JSON default, and fmod(infinity, n) is
      // not a constant expression.
      if (!is_finite(static_cast<double>(value))) {
        return {};
      }
    }
    std::string_view reason{};
    template for (constexpr auto constraint : checked_constraints_v<Member>) {
      if (!meets<constraint>(value, no_json{}, default_check{reason})) {
        return reason;
      }
    }
    return {};
  }
}

// The first constraint that a default value breaks, and where inside the
// value: a member key, an element index or a map key, starting at the default.
struct default_violation {
  std::string path{};
  std::string_view reason{};
};

template <typename Value>
consteval std::optional<default_violation> value_violation(const Value& value,
                                                           std::size_t depth);

template <std::meta::info Member, typename Value>
consteval std::optional<default_violation> member_violation(const Value& value,
                                                            const std::size_t depth) {
  if (const auto reason = default_reason<Member>(value); !reason.empty()) {
    return default_violation{.reason = reason};
  }
  return value_violation(value, depth);
}

consteval std::optional<default_violation>
inside(std::optional<default_violation> found, const std::string& step) {
  if (found) {
    found->path.insert(0, step);
  }
  return found;
}

template <typename Value>
consteval std::optional<default_violation>
container_violation(const Value& value, const std::size_t depth) {
  constexpr auto kind = kind_of(^^Value);
  if constexpr (kind == value_kind::sequence || kind == value_kind::tuple) {
    std::optional<default_violation> found{};
    visit_positions(value, [&](const auto& item, const std::size_t index) {
      found = inside(value_violation(item, depth + 1), "[" + decimal(index) + "]");
      return !found;
    });
    return found;
  } else if constexpr (kind == value_kind::map) {
    for (const auto& [key, mapped] : ordered_entries(value)) {
      std::string step{"["};
      append_json_string(step, key);
      step += "]";
      if (auto found = inside(value_violation(mapped, depth + 1), step)) {
        return found;
      }
    }
    return std::nullopt;
  } else if constexpr (kind == value_kind::aggregate) {
    template for (constexpr auto field : field_layouts_v<Value>) {
      const auto& owner = declaring_object<field.path, field.depth>(value);
      if (auto found =
              inside(member_violation<field.member>(owner.[:field.member:], depth + 1),
                     "." + owned_text(field.key_view()))) {
        return found;
      }
    }
    return std::nullopt;
  } else {
    return std::nullopt;
  }
}

// A default is a whole value, so every field of a nested object in it counts,
// even a required one, and a transparent wrapper's member as well. Adapter
// conversions are not constant expressions, so an adapted value is skipped.
template <typename Value>
consteval std::optional<default_violation> value_violation(const Value& value,
                                                           const std::size_t depth) {
  constexpr auto kind = kind_of(^^Value);
  if constexpr (!has_checks_v<Value> || kind == value_kind::adapted) {
    return std::nullopt;
  } else if constexpr (kind == value_kind::optional) {
    return value ? value_violation(*value, depth) : std::nullopt;
  } else if constexpr (kind == value_kind::indirect) {
    return value.valueless_after_move() ? std::nullopt : value_violation(*value, depth);
  } else if constexpr (kind == value_kind::transparent) {
    constexpr std::meta::info member = transparent_member_of(^^Value);
    return member_violation<member>(value.[:member:], depth);
  } else if constexpr (kind == value_kind::variant) {
    return value.valueless_by_exception()
               ? std::nullopt
               : std::visit(
                     [depth](const auto& alternative) {
                       return value_violation(alternative, depth);
                     },
                     value);
  } else if (depth == max_json_depth) {
    return std::nullopt;
  } else {
    return container_violation(value, depth);
  }
}

consteval std::string_view default_problem(const std::string& subject,
                                           const default_violation& found) {
  return static_string(subject + " default" +
                       (found.path.empty() ? "" : " at " + found.path) + " " +
                       owned_text(found.reason));
}

template <typename Owner> consteval std::string_view object_default_problem() {
  if constexpr (constant_defaults<Owner>) {
    // Read the actual outer initializer, including overrides of flattened
    // defaults and of the members of a nested object or container it holds.
    Owner object = Owner();
    template for (constexpr auto field : field_layouts_v<Owner>) {
      using Value = std::remove_cvref_t<typename[:value_type_of(field.member):]>;
      if constexpr (!field.required && !field.omit_null &&
                    (!checked_constraints_v<field.member>.empty() ||
                     has_checks_v<Value>)) {
        const auto& owner = declaring_object<field.path, field.depth>(object);
        if (const auto found =
                member_violation<field.member>(owner.[:field.member:], 0)) {
          return default_problem(display(std::meta::parent_of(field.member)) + "::" +
                                     owned_text(std::meta::identifier_of(field.member)),
                                 *found);
        }
      }
    }
  }
  return {};
}

// A transparent root has no owner in the schema graph, but its schema states
// its member's initializer as the default.
template <typename Type> consteval std::string_view root_default_problem() {
  if constexpr (kind_of(^^Type) == value_kind::transparent && constant_value<Type>) {
    if (const auto found = value_violation(Type(), 0)) {
      return default_problem(display(^^Type), *found);
    }
  }
  return {};
}

consteval auto default_owners(std::meta::info type) {
  schema_graph graph{};
  graph.add(type);
  std::vector<std::meta::info> owners{};
  for (const auto& entry : graph.nodes) {
    owners.push_back(entry.node.type);
  }
  return std::define_static_array(owners);
}

} // namespace schemacpp::detail
