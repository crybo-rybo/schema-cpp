#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <meta>
#include <scrydantic/detail/checks.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/json_number.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Constexpr default-value JSON writer; omits "default" if encode() parity is unsure.
namespace scrydantic::detail {

template <typename Type>
consteval bool append_default(std::string& output, const Type& value,
                              std::size_t depth);

template <typename Integer>
consteval void append_default_integer(std::string& output, const Integer value) {
  if constexpr (std::signed_integral<Integer>) {
    if (value < 0) {
      output.push_back('-');
      // Unsigned negation avoids signed overflow on INT64_MIN.
      output += decimal(std::uint64_t{0} - static_cast<std::uint64_t>(value));
      return;
    }
  }
  output += decimal(static_cast<std::uint64_t>(value));
}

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
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (index != 0) {
      output.push_back(',');
    }
    if (!append_default(output, value[index], depth + 1)) {
      return false;
    }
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
  output.push_back('{');
  bool first = true;
  const auto separate = [&output, &first] {
    if (!first) {
      output.push_back(',');
    }
    first = false;
  };
  constexpr std::string_view key_of_tag = tag_key_of(^^Type);
  bool tag_pending = Tagged;
  const auto write_tag = [&] {
    if (tag_pending) {
      separate();
      append_json_string(output, key_of_tag);
      output.push_back(':');
      append_json_string(output, tag_of(^^Type).value_or(""));
      tag_pending = false;
    }
  };
  if (Tagged && !(is_utf8(tag_of(^^Type).value_or("")) && is_utf8(key_of_tag))) {
    return false;
  }
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    constexpr std::meta::info member = field.member;
    constexpr std::string_view key = field.key_view();
    if (!is_utf8(key)) {
      return false;
    }
    if (key > key_of_tag) {
      write_tag();
    }
    const auto& owner = declaring_object<field.path, field.depth>(value);
    bool present = true;
    if constexpr (field.omit_null) {
      present = owner.[:member:].has_value();
    }
    if (present) {
      separate();
      append_json_string(output, key);
      output.push_back(':');
      if (!append_default(output, owner.[:member:], depth + 1)) {
        return false;
      }
    }
  }
  write_tag();
  output.push_back('}');
  return true;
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
    append_default_integer(output, value);
    return true;
  } else if constexpr (kind == value_kind::floating) {
    return append_default_number(output, value);
  } else if constexpr (kind == value_kind::string) {
    append_json_string(output, value);
    return is_utf8(value);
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
  } else if constexpr (kind == value_kind::sequence) {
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

template <typename Owner> consteval bool spells_defaults() {
  static_cast<void>(spelled_defaults<Owner>());
  return true;
}

template <typename Owner>
concept constant_defaults =
    requires { typename std::bool_constant<spells_defaults<Owner>()>; };

template <typename Owner> consteval std::span<const static_text> static_defaults() {
  std::vector<static_text> defaults{};
  if constexpr (constant_defaults<Owner>) {
    for (const auto& text : spelled_defaults<Owner>()) {
      const auto spelled = static_string(text);
      defaults.push_back({.data = spelled.data(), .size = spelled.size()});
    }
  }
  return std::define_static_array(defaults);
}

template <typename Owner>
inline constexpr std::span<const static_text> defaults_v = static_defaults<Owner>();

// Scalar wrapper so extract() can read one member default without returning a span.
template <typename Owner, std::size_t Index>
inline constexpr static_text default_text_v =
    Index < defaults_v<Owner>.size() ? defaults_v<Owner>[Index] : static_text{};

consteval std::string_view default_of(const std::meta::info member) {
  const auto owner = std::meta::parent_of(member);
  const auto members = data_members_of(owner);
  const auto index =
      static_cast<std::size_t>(std::ranges::find(members, member) - members.begin());
  // Parenthesized so clang-format, which does not know `^^`, lays it out.
  const auto variable = (^^default_text_v);
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute(variable, {owner, std::meta::reflect_constant(index)}));
  return {text.data, text.size};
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

template <typename Owner> consteval std::string_view object_default_problem() {
  if constexpr (constant_defaults<Owner>) {
    // Read the actual outer initializer, including overrides of flattened defaults.
    Owner object = Owner();
    template for (constexpr auto field : field_layouts_v<Owner>) {
      if constexpr (!field.required && !field.omit_null &&
                    !checked_constraints_v<field.member>.empty()) {
        const auto& owner = declaring_object<field.path, field.depth>(object);
        const auto reason = default_reason<field.member>(owner.[:field.member:]);
        if (!reason.empty()) {
          return static_string(display(std::meta::parent_of(field.member)) + "::" +
                               owned_text(std::meta::identifier_of(field.member)) +
                               " default " + owned_text(reason));
        }
      }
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

} // namespace scrydantic::detail
