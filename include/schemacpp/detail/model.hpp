#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <flat_map>
#include <functional>
#include <inplace_vector>
#include <limits>
#include <map>
#include <memory>
#include <meta>
#include <optional>
#include <ranges>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace schemacpp {

template <typename Type> struct adapter;

} // namespace schemacpp

// Shared consteval type model for family checks, codec, and schema generation.
namespace schemacpp::detail {

template <typename Type>
concept constant_value =
    requires { typename std::bool_constant<(static_cast<void>(Type()), true)>; };

// Leaf kinds precede composite kinds for single-comparison partitioning.
enum class value_kind : std::uint8_t {
  unsupported,
  boolean,
  integer,
  floating,
  string,
  string_view,
  bytes,
  bytes_view,
  json,
  json_object,
  json_array,
  literal,
  enumeration,
  optional,
  indirect,
  sequence,
  tuple,
  map,
  variant,
  transparent,
  adapted,
  aggregate,
};

consteval bool is_raw_json(const value_kind kind) {
  return kind == value_kind::json || kind == value_kind::json_object ||
         kind == value_kind::json_array;
}

consteval bool is_typed_json(const value_kind kind) {
  return kind == value_kind::json_object || kind == value_kind::json_array;
}

consteval std::meta::info plain_type(const std::meta::info type) {
  return std::meta::dealias(std::meta::remove_cvref(std::meta::dealias(type)));
}

// Forces instantiation via size_of first: GCC answers class queries on
// uninstantiated specializations.
consteval bool is_complete_class(const std::meta::info type) {
  try {
    static_cast<void>(std::meta::size_of(type));
  } catch (const std::meta::exception&) {
    return false;
  }
  return std::meta::is_complete_type(type);
}

consteval bool is_specialization_of(const std::meta::info type,
                                    const std::meta::info template_reflection) {
  return std::meta::has_template_arguments(type) &&
         std::meta::template_of(type) == template_reflection;
}

consteval bool is_character_type(const std::meta::info type) {
  // Each reflection is parenthesized: ^^char && ... would parse as ^^(char&&).
  for (const auto character : {(^^char), (^^signed char), (^^unsigned char),
                               (^^wchar_t), (^^char8_t), (^^char16_t), (^^char32_t)}) {
    if (type == character) {
      return true;
    }
  }
  return false;
}

consteval bool is_map_template(const std::meta::info type) {
  return is_specialization_of(type, ^^std::map) ||
         is_specialization_of(type, ^^std::flat_map) ||
         is_specialization_of(type, ^^std::unordered_map);
}

consteval bool has_annotation(std::meta::info entity, std::meta::info what);

enum class sequence_kind : std::uint8_t {
  none,
  dynamic,
  bounded,
  exact,
  set,
  borrowed
};

consteval sequence_kind sequence_kind_of(const std::meta::info reflected) {
  const auto type = plain_type(reflected);
  if (!std::meta::has_template_arguments(type)) {
    return sequence_kind::none;
  }
  const auto container = std::meta::template_of(type);
  if (container == (^^std::vector)) {
    return sequence_kind::dynamic;
  }
  if (container == (^^std::inplace_vector)) {
    return sequence_kind::bounded;
  }
  if (container == (^^std::set) || container == (^^std::unordered_set)) {
    return sequence_kind::set;
  }
  if (container == (^^std::span)) {
    return sequence_kind::borrowed;
  }
  return container == (^^std::array) ? sequence_kind::exact : sequence_kind::none;
}

// Probe the customization with ordinary C++ lookup. A malformed definition
// must be diagnosable by SupportedValue without instantiating a converter.
struct adapter_info {
  bool present{};
  std::meta::info wire{};
  bool from_wire{};
  bool to_wire{};
};

template <typename Type>
inline constexpr adapter_info adapter_info_v = [] consteval {
  using Adapter = adapter<Type>;
  adapter_info result{};
  if constexpr (requires { sizeof(Adapter); }) {
    result.present = true;
    if constexpr (requires { typename Adapter::wire_type; }) {
      using Wire = typename Adapter::wire_type;
      if constexpr (std::is_object_v<Wire> && !std::is_array_v<Wire> &&
                    std::same_as<Wire, std::remove_cv_t<Wire>> &&
                    requires { sizeof(Wire); }) {
        result.wire = ^^Wire;
        result.from_wire = requires(Wire&& wire) {
          { Adapter::from_wire(std::move(wire)) } -> std::same_as<Result<Type>>;
        };
        result.to_wire = requires(const Type& value) {
          { Adapter::to_wire(value) } -> std::same_as<Result<Wire>>;
        };
      }
    }
  }
  return result;
}();

consteval adapter_info adapter_of(const std::meta::info type) {
  return std::meta::extract<adapter_info>(
      std::meta::substitute((^^adapter_info_v), {plain_type(type)}));
}

consteval value_kind bytes_kind_of(const std::meta::info type) {
  if (is_specialization_of(type, ^^std::vector) &&
      plain_type(std::meta::template_arguments_of(type)[0]) == (^^std::byte)) {
    return value_kind::bytes;
  }
  if (is_specialization_of(type, ^^std::span) &&
      plain_type(std::meta::template_arguments_of(type)[0]) == (^^std::byte)) {
    return value_kind::bytes_view;
  }
  return value_kind::unsupported;
}

consteval value_kind class_kind_of(const std::meta::info type) {
  if (!std::meta::is_class_type(type) || !is_complete_class(type)) {
    return value_kind::unsupported;
  }
  if (std::meta::is_aggregate_type(type)) {
    return has_annotation(type, ^^transparent_t) ? value_kind::transparent
                                                 : value_kind::aggregate;
  }
  return adapter_of(type).present ? value_kind::adapted : value_kind::unsupported;
}

consteval value_kind template_kind_of(const std::meta::info type) {
  if (is_specialization_of(type, ^^literal)) {
    return value_kind::literal;
  }
  if (is_specialization_of(type, ^^std::optional)) {
    return value_kind::optional;
  }
  if (is_specialization_of(type, ^^std::indirect)) {
    return value_kind::indirect;
  }
  if (const auto bytes = bytes_kind_of(type); bytes != value_kind::unsupported) {
    return bytes;
  }
  if (sequence_kind_of(type) != sequence_kind::none) {
    return value_kind::sequence;
  }
  if (is_specialization_of(type, ^^std::pair) ||
      is_specialization_of(type, ^^std::tuple)) {
    return value_kind::tuple;
  }
  // Maps need std::string keys; comparators/allocators do not affect JSON layout.
  if (is_map_template(type)) {
    return std::meta::dealias(std::meta::template_arguments_of(type)[0]) ==
                   plain_type(^^std::string)
               ? value_kind::map
               : value_kind::unsupported;
  }
  if (is_specialization_of(type, ^^std::variant)) {
    return value_kind::variant;
  }
  return class_kind_of(type);
}

consteval value_kind kind_of(const std::meta::info reflected) {
  const auto type = plain_type(reflected);
  if (type == (^^bool)) {
    return value_kind::boolean;
  }
  if (std::meta::is_integral_type(type)) {
    return is_character_type(type) || std::meta::size_of(type) > sizeof(std::uint64_t)
               ? value_kind::unsupported
               : value_kind::integer;
  }
  if (type == (^^float) || type == (^^double)) {
    return value_kind::floating;
  }
  if (type == plain_type(^^std::string)) {
    return value_kind::string;
  }
  if (type == plain_type(^^std::string_view)) {
    return value_kind::string_view;
  }
  if (type == (^^schemacpp::Json)) {
    return value_kind::json;
  }
  if (type == (^^schemacpp::JsonObject)) {
    return value_kind::json_object;
  }
  if (type == (^^schemacpp::JsonArray)) {
    return value_kind::json_array;
  }
  if (std::meta::is_enum_type(type)) {
    return value_kind::enumeration;
  }
  return template_kind_of(type);
}

consteval std::vector<std::meta::info> all_members_of(const std::meta::info type) {
  return std::meta::nonstatic_data_members_of(type,
                                              std::meta::access_context::unchecked());
}

consteval bool is_extra(const std::meta::info member) {
  return !std::meta::annotations_of_with_type(member, ^^extra_t).empty();
}

// Internal members have no wire representation. A map of extra properties
// participates in validation and schema traversal but has no key of its own.
consteval std::vector<std::meta::info>
data_members_of(const std::meta::info type, const bool include_extra = false) {
  auto members = all_members_of(type);
  std::erase_if(members, [include_extra](const std::meta::info member) {
    return !std::meta::annotations_of_with_type(member, ^^skip_t).empty() ||
           (!include_extra && is_extra(member));
  });
  return members;
}

consteval std::meta::info element_of(const std::meta::info container) {
  return std::meta::template_arguments_of(plain_type(container))[0];
}

consteval std::size_t sequence_extent(const std::meta::info sequence) {
  return std::meta::extract<std::size_t>(
      std::meta::template_arguments_of(plain_type(sequence))[1]);
}

// Tuple slots need their static types as well as their runtime JSON indices.
template <typename Array, typename Visit>
constexpr bool visit_positions(Array& value, Visit visit) {
  std::size_t index = 0;
  if constexpr (kind_of(^^Array) == value_kind::tuple) {
    return std::apply([&](auto&... item) { return (visit(item, index++) && ...); },
                      value);
  } else {
    for (auto& item : value) {
      if (!visit(item, index++)) {
        return false;
      }
    }
    return true;
  }
}

consteval std::meta::info mapped_of(const std::meta::info map) {
  return std::meta::template_arguments_of(plain_type(map))[1];
}

// std::map and std::flat_map with std::less<std::string> or std::less<>.
consteval bool iterates_in_key_order(const std::meta::info map) {
  const auto type = plain_type(map);
  if (!is_specialization_of(type, ^^std::map) &&
      !is_specialization_of(type, ^^std::flat_map)) {
    return false;
  }
  const auto comparator = std::meta::dealias(std::meta::template_arguments_of(type)[2]);
  // Parenthesized for clang-format (does not understand ^^).
  return comparator == (^^std::less<std::string>) || comparator == (^^std::less<>);
}

// Lightweight sorted view for unordered or custom-comparator maps.
// Keeps up to 16 entries on the stack (zero heap allocs) and caches keys beside
// value pointers to avoid chasing hash-node pointers during std::ranges::sort.
template <typename Map> class ordered_map_entries {
public:
  using mapped_type = typename Map::mapped_type;

  struct entry {
    std::string_view key{};
    const mapped_type* mapped{};
  };

  class iterator {
  public:
    using difference_type = std::ptrdiff_t;
    using value_type = std::pair<std::string_view, const mapped_type&>;

    constexpr iterator() noexcept = default;
    constexpr explicit iterator(const entry* ptr) noexcept : ptr_{ptr} {}

    [[nodiscard]] constexpr value_type operator*() const noexcept {
      return {ptr_->key, *ptr_->mapped};
    }
    constexpr iterator& operator++() noexcept {
      ++ptr_;
      return *this;
    }
    constexpr void operator++(int) noexcept { ++ptr_; }
    constexpr bool operator==(const iterator& other) const noexcept = default;

  private:
    const entry* ptr_{};
  };

  constexpr explicit ordered_map_entries(const Map& value) {
    const std::size_t n = value.size();
    entry* dest = nullptr;
    if (n <= inline_capacity) {
      dest = small_.data();
    } else {
      large_.resize(n);
      dest = large_.data();
    }
    std::size_t i = 0;
    for (const auto& [k, v] : value) {
      dest[i++] = {std::string_view{k}, std::addressof(v)};
    }
    count_ = n;
    if (n > 1) {
      std::ranges::sort(dest, dest + n, {}, &entry::key);
    }
  }

  [[nodiscard]] constexpr iterator begin() const noexcept {
    return iterator{count_ <= inline_capacity ? small_.data() : large_.data()};
  }
  [[nodiscard]] constexpr iterator end() const noexcept {
    const entry* base = count_ <= inline_capacity ? small_.data() : large_.data();
    return iterator{base + count_};
  }

private:
  static constexpr std::size_t inline_capacity = 16;
  std::array<entry, inline_capacity> small_{};
  std::vector<entry> large_{};
  std::size_t count_{};
};

// The runtime writer and schema defaults use the same canonical key order.
// Sort cached key/value pairs for unordered maps or custom comparators.
template <typename Map> constexpr auto ordered_entries(const Map& value) {
  if constexpr (iterates_in_key_order(^^Map)) {
    return std::views::all(value);
  } else {
    return ordered_map_entries<Map>{value};
  }
}

template <typename Map, typename Write>
constexpr bool append_map_entries(std::string& output, const Map& value, Write write) {
  output.push_back('{');
  bool first = true;
  for (const auto& [key, mapped] : ordered_entries(value)) {
    if (!first) {
      output.push_back(',');
    }
    first = false;
    if (!write(key, mapped)) {
      return false;
    }
  }
  output.push_back('}');
  return true;
}

// Unwraps any std::indirect layers to the underlying value type.
consteval std::meta::info owned_type(const std::meta::info type) {
  auto owned = plain_type(type);
  while (kind_of(owned) == value_kind::indirect) {
    owned = plain_type(element_of(owned));
  }
  return owned;
}

consteval std::vector<std::meta::info> alternatives_of(const std::meta::info variant) {
  return std::meta::template_arguments_of(plain_type(variant));
}

// `what` reflects an annotation type or class template.
consteval bool annotation_matches(const std::meta::info annotation,
                                  const std::meta::info what) {
  const auto type = plain_type(std::meta::type_of(annotation));
  return std::meta::is_template(what) ? is_specialization_of(type, what) : type == what;
}

consteval std::size_t annotation_count(const std::meta::info entity,
                                       const std::meta::info what) {
  std::size_t count = 0;
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, what)) {
      ++count;
    }
  }
  return count;
}

consteval bool has_annotation(const std::meta::info entity,
                              const std::meta::info what) {
  return annotation_count(entity, what) != 0;
}

// Structural pointer+size pair for static strings (std::string_view is non-structural).
struct static_text {
  const char* data{};
  std::size_t size{};
};

template <auto Annotation>
inline constexpr static_text annotation_text_v{Annotation.text,
                                               sizeof(Annotation.text) - 1};

consteval std::string_view annotation_text(const std::meta::info annotation) {
  // Parenthesized for clang-format (does not understand ^^).
  const auto variable = (^^annotation_text_v);
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute(variable, {std::meta::constant_of(annotation)}));
  return {text.data, text.size};
}

consteval std::optional<std::string_view>
annotated_text(const std::meta::info entity,
               const std::meta::info template_reflection) {
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, template_reflection)) {
      return annotation_text(annotation);
    }
  }
  return std::nullopt;
}

consteval char ascii_upper(const char character) {
  return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A')
                                              : character;
}

consteval char ascii_lower(const char character) {
  return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                              : character;
}

consteval char in_case(const naming_rule rule, const char character,
                       const bool starts_word, const bool first_word) {
  switch (rule) {
  case naming_rule::camel_case:
    if (!starts_word) {
      return character;
    }
    return first_word ? ascii_lower(character) : ascii_upper(character);
  case naming_rule::pascal_case:
    return starts_word ? ascii_upper(character) : character;
  case naming_rule::kebab_case:
    return ascii_lower(character);
  case naming_rule::screaming_snake_case:
    return ascii_upper(character);
  }
  return character;
}

consteval std::string_view word_separator(const naming_rule rule) {
  switch (rule) {
  case naming_rule::kebab_case:
    return "-";
  case naming_rule::screaming_snake_case:
    return "_";
  default:
    return {};
  }
}

// Splits on '_' only (preserves leading '_', drops trailing '_' e.g. default_).
consteval std::string renamed(const std::string_view identifier,
                              const naming_rule rule) {
  std::string text{};
  std::size_t at = 0;
  for (; at < identifier.size() && identifier[at] == '_'; ++at) {
    text.push_back('_');
  }
  bool first_word = true;
  bool starts_word = true;
  for (; at < identifier.size(); ++at) {
    if (identifier[at] == '_') {
      starts_word = true;
      continue;
    }
    if (starts_word && !first_word) {
      for (const char character : word_separator(rule)) {
        text.push_back(character);
      }
    }
    text.push_back(in_case(rule, identifier[at], starts_word, first_word));
    starts_word = false;
    first_word = false;
  }
  return text;
}

consteval std::optional<naming_rule> naming_rule_of(const std::meta::info scope) {
  for (const auto annotation : std::meta::annotations_of(scope)) {
    if (annotation_matches(annotation, ^^rename_all)) {
      return std::meta::extract<rename_all>(annotation).rule;
    }
  }
  return std::nullopt;
}

// rename_all applies only to its declaring class/enum, not flattened or nested types.
// A parameter's parent is a function, which never renames its arguments, even
// when a rename_all there is diagnosed only on tool functions.
consteval std::string_view declared_name_of(const std::meta::info entity) {
  const auto identifier = std::meta::identifier_of(entity);
  const auto parent = std::meta::parent_of(entity);
  const auto rule = std::meta::is_type(parent) ? naming_rule_of(parent)
                                               : std::optional<naming_rule>{};
  if (!rule) {
    return identifier;
  }
  const auto text = renamed(identifier, *rule);
  return {std::define_static_string(text), text.size()};
}

template <typename Model> struct synthesized_patch;

// The generated aggregate is the nested type of synthesized_patch<Model>.
consteval std::meta::info patch_model_of(const std::meta::info type) {
  const auto scope = std::meta::parent_of(plain_type(type));
  if (is_specialization_of(scope, ^^synthesized_patch)) {
    return std::meta::template_arguments_of(scope).front();
  }
  return {};
}

struct patch_member_t {
  std::meta::info original;
};

consteval std::meta::info patch_source(const std::meta::info member) {
  for (const auto annotation :
       std::meta::annotations_of_with_type(member, ^^patch_member_t)) {
    return std::meta::extract<patch_member_t>(annotation).original;
  }
  return {};
}

consteval std::string_view json_key_of(const std::meta::info member) {
  if (const auto source = patch_source(member); source != std::meta::info{}) {
    return json_key_of(source);
  }
  if (const auto key = annotated_text(member, ^^name)) {
    return *key;
  }
  return declared_name_of(member);
}

consteval std::string_view json_name_of(const std::meta::info enumerator) {
  if (const auto text = annotated_text(enumerator, ^^name)) {
    return *text;
  }
  return declared_name_of(enumerator);
}

consteval std::optional<std::string_view> tag_of(const std::meta::info type) {
  return annotated_text(plain_type(type), ^^tag);
}

consteval std::string_view tag_key_of(const std::meta::info type) {
  return annotated_text(plain_type(type), ^^tag_key).value_or("type");
}

consteval bool is_default_tagged(const std::meta::info type) {
  return has_annotation(plain_type(type), ^^default_tag_t);
}

consteval bool ignores_unknown(const std::meta::info type) {
  return has_annotation(plain_type(type), ^^ignore_unknown_t);
}

// Internal marker on synthesized optional members for defaulted function parameters.
struct defaulted_argument_t {};

consteval bool is_defaulted_argument(const std::meta::info member) {
  return has_annotation(member, ^^defaulted_argument_t);
}

// An outer optional tracks presence independently of the value's nullability.
consteval bool tracks_presence(const std::meta::info member) {
  return is_defaulted_argument(member) || (patch_source(member) != std::meta::info{} &&
                                           !has_annotation(member, ^^flatten_t));
}

consteval std::meta::info value_type_of(const std::meta::info member) {
  const auto type = std::meta::type_of(member);
  return tracks_presence(member) ? element_of(type) : type;
}

consteval bool omits_null(const std::meta::info owner, const std::meta::info member) {
  if (tracks_presence(member)) {
    return true;
  }
  if (kind_of(std::meta::type_of(member)) != value_kind::optional) {
    return false;
  }
  if (has_annotation(member, ^^skip_null_t)) {
    return true;
  }
  return !has_annotation(member, ^^emit_null_t) && has_annotation(owner, ^^skip_null_t);
}

consteval bool defaults_on_error(const std::meta::info owner,
                                 const std::meta::info member) {
  return has_annotation(member, ^^default_on_error_t) ||
         has_annotation(owner, ^^default_on_error_t);
}

consteval bool is_optional_on_input(const std::meta::info member) {
  if (std::meta::is_nonstatic_data_member(member)) {
    return std::meta::has_default_member_initializer(member) ||
           omits_null(std::meta::parent_of(member), member);
  }
  return kind_of(value_type_of(member)) == value_kind::optional &&
         has_annotation(member, ^^skip_null_t);
}

// Checks aggregate type so walks stay within aggregates even before validation.
consteval bool is_flattened(const std::meta::info member) {
  return has_annotation(member, ^^flatten_t) &&
         kind_of(std::meta::type_of(member)) == value_kind::aggregate;
}

enum class alternative_kind : std::uint8_t {
  none,
  null,
  boolean,
  integer,
  number,
  string,
  array,
  object,
};

consteval std::meta::info transparent_member_of(const std::meta::info type) {
  const auto members = all_members_of(plain_type(type));
  return members.size() == 1U ? members.front() : std::meta::info{};
}

// Depth cap prevents infinite loops on malformed/cyclic transparent wrappers.
consteval std::meta::info unwrap_transparent(const std::meta::info reflected,
                                             const bool follow_indirect = false) {
  auto type = plain_type(reflected);
  for (std::size_t depth = 0; depth < 64; ++depth) {
    const auto kind = kind_of(type);
    if (follow_indirect && kind == value_kind::indirect) {
      type = plain_type(element_of(type));
      continue;
    }
    if (kind == value_kind::adapted) {
      const auto wire = adapter_of(type).wire;
      if (wire == std::meta::info{}) {
        break;
      }
      type = plain_type(wire);
      continue;
    }
    if (kind != value_kind::transparent) {
      break;
    }
    const auto member = transparent_member_of(type);
    if (member == std::meta::info{}) {
      break;
    }
    type = plain_type(std::meta::type_of(member));
  }
  return type;
}

template <typename Type> using literal_scalar = std::remove_cv_t<decltype(Type::value)>;

// std::monostate is null only as a variant alternative (empty aggregate elsewhere).
consteval alternative_kind alternative_kind_of(const std::meta::info alternative) {
  if (plain_type(alternative) == (^^std::monostate)) {
    return alternative_kind::null;
  }
  const auto type = unwrap_transparent(alternative);
  const auto kind = kind_of(type);
  if (kind == value_kind::literal) {
    return alternative_kind_of(std::meta::substitute((^^literal_scalar), {type}));
  }
  constexpr std::array kinds{
      std::pair{value_kind::boolean, alternative_kind::boolean},
      std::pair{value_kind::integer, alternative_kind::integer},
      std::pair{value_kind::floating, alternative_kind::number},
      std::pair{value_kind::string, alternative_kind::string},
      std::pair{value_kind::string_view, alternative_kind::string},
      std::pair{value_kind::bytes, alternative_kind::string},
      std::pair{value_kind::bytes_view, alternative_kind::string},
      std::pair{value_kind::enumeration, alternative_kind::string},
      std::pair{value_kind::sequence, alternative_kind::array},
      std::pair{value_kind::tuple, alternative_kind::array},
      std::pair{value_kind::json_array, alternative_kind::array},
      std::pair{value_kind::map, alternative_kind::object},
      std::pair{value_kind::aggregate, alternative_kind::object},
      std::pair{value_kind::json_object, alternative_kind::object},
  };
  for (const auto& [value, mapped] : kinds) {
    if (value == kind) {
      return mapped;
    }
  }
  return alternative_kind::none;
}

consteval bool is_tagged_alternative(const std::meta::info alternative) {
  return kind_of(alternative) == value_kind::aggregate &&
         tag_of(alternative).has_value();
}

consteval std::meta::info default_alternative_of(const std::meta::info variant) {
  for (const auto alternative : alternatives_of(variant)) {
    if (is_tagged_alternative(alternative) && is_default_tagged(alternative)) {
      return alternative;
    }
  }
  return {};
}

consteval std::meta::info alternative_of_kind(const std::meta::info variant,
                                              const alternative_kind kind) {
  for (const auto alternative : alternatives_of(variant)) {
    if (alternative_kind_of(alternative) == kind) {
      return alternative;
    }
  }
  return {};
}

template <typename Variant, alternative_kind Kind>
inline constexpr std::meta::info kind_alternative_v =
    alternative_of_kind(^^Variant, Kind);

template <typename Variant, alternative_kind Kind>
inline constexpr bool has_kind_v =
    kind_alternative_v<Variant, Kind> != std::meta::info{};

struct declared_field {
  std::meta::info member{};
  // Enclosing flattened members, outermost first.
  std::vector<std::meta::info> path{};
};

consteval void append_declared_fields(std::vector<declared_field>& fields,
                                      const std::meta::info type,
                                      std::vector<std::meta::info>& path,
                                      const bool include_extra) {
  for (const auto member : data_members_of(type, include_extra)) {
    if (is_flattened(member)) {
      path.push_back(member);
      append_declared_fields(fields, plain_type(std::meta::type_of(member)), path,
                             include_extra);
      path.pop_back();
    } else {
      fields.push_back({.member = member, .path = path});
    }
  }
}

// Declaration-order fields with flattened members expanded in place.
consteval std::vector<declared_field>
declared_fields_of(const std::meta::info type, const bool include_extra = false) {
  std::vector<declared_field> fields{};
  std::vector<std::meta::info> path{};
  append_declared_fields(fields, plain_type(type), path, include_extra);
  return fields;
}

// Structural field descriptor for static storage (std::string_view is non-structural).
struct field_layout {
  std::meta::info member{};
  const std::meta::info* path{};
  std::size_t depth{};
  const char* key{};
  std::size_t key_size{};
  std::size_t declared_index{};
  bool omit_null{};
  bool required{};
  bool default_on_error{};

  [[nodiscard]] consteval std::string_view key_view() const noexcept {
    return {key, key_size};
  }
};

// Class annotations follow each member's declaring class, not enclosing classes.
consteval field_layout field_of(const declared_field& field,
                                const std::size_t declared_index) {
  const auto key = json_key_of(field.member);
  const auto owner = std::meta::parent_of(field.member);
  const bool omit = omits_null(owner, field.member);
  const bool defaulted =
      std::meta::has_default_member_initializer(field.member) ||
      std::ranges::any_of(field.path, [](const std::meta::info flattened) {
        return std::meta::has_default_member_initializer(flattened);
      });
  const bool required = !omit && !defaulted;
  return field_layout{
      .member = field.member,
      .path = std::define_static_array(field.path).data(),
      .depth = field.path.size(),
      .key = std::define_static_string(key),
      .key_size = key.size(),
      .declared_index = declared_index,
      .omit_null = omit,
      .required = required,
      .default_on_error = !required && defaults_on_error(owner, field.member),
  };
}

// Sorted by final JSON key (canonical object order).
consteval std::vector<field_layout> fields_of(const std::meta::info type) {
  std::vector<field_layout> fields{};
  const auto declared = declared_fields_of(type);
  for (std::size_t position = 0; position < declared.size(); ++position) {
    fields.push_back(field_of(declared[position], position));
  }
  std::ranges::sort(fields, {},
                    [](const field_layout& field) { return field.key_view(); });
  return fields;
}

template <typename Type>
inline constexpr auto field_layouts_v = std::define_static_array(fields_of(^^Type));

// Each accepted spelling points to its canonical field. Slots follow the
// caller's order (declaration order for diagnostics, key order for decoding).
struct input_key {
  std::string_view key;
  std::size_t slot;
};

consteval std::vector<input_key> accepted_keys(const auto& fields, auto member_of) {
  std::vector<input_key> keys{};
  keys.reserve(fields.size());
  std::size_t slot = 0;
  for (const auto& field : fields) {
    const auto member = std::invoke(member_of, field);
    keys.push_back({json_key_of(member), slot});
    for (const auto annotation : std::meta::annotations_of(member)) {
      if (annotation_matches(annotation, ^^alias)) {
        keys.push_back({annotation_text(annotation), slot});
      }
    }
    ++slot;
  }
  return keys;
}

template <typename Type>
inline constexpr std::size_t alias_count_v = [] consteval {
  std::size_t count = 0;
  for (const auto& field : field_layouts_v<Type>) {
    count += annotation_count(field.member, ^^alias);
  }
  return count;
}();

// Only instantiated for models with aliases. Ordinary models retain the
// original key table and pointer-only value slots.
template <typename Type>
inline constexpr auto decode_keys_v = [] consteval {
  constexpr auto fields = field_layouts_v<Type>;
  std::array<input_key, fields.size() + alias_count_v<Type>> names{};
  std::ranges::copy(accepted_keys(fields, &field_layout::member), names.begin());
  std::ranges::sort(names, {}, &input_key::key);
  return names;
}();

template <typename Type, std::meta::info Member>
inline constexpr std::size_t field_position_v = [] {
  std::size_t position = 0;
  while (field_layouts_v<Type>[position].member != Member) {
    ++position;
  }
  return position;
}();

template <const std::meta::info* Path, std::size_t Depth, std::size_t At = 0>
[[nodiscard]] constexpr auto& declaring_object(auto& object) noexcept {
  if constexpr (At == Depth) {
    return object;
  } else {
    return declaring_object<Path, Depth, At + 1>(
        std::forward_like<decltype(object)>(object.[:Path[At]:]));
  }
}

consteval field_layout extra_field_of(const std::meta::info type) {
  for (const auto& field : declared_fields_of(type, true)) {
    if (is_extra(field.member)) {
      return field_of(field, 0);
    }
  }
  return {};
}

template <typename Type> inline constexpr auto extra_field_v = extra_field_of(^^Type);

template <typename Type>
inline constexpr bool has_extra_v = extra_field_v<Type>.member != std::meta::info{};

template <typename Type>
[[nodiscard]] constexpr auto& extra_store(Type& object) noexcept {
  constexpr auto field = extra_field_v<std::remove_cv_t<Type>>;
  return declaring_object<field.path, field.depth>(object).[:field.member:];
}

// Interleave dynamic properties with the sorted fields and optional discriminator.
// Even an omitted field reserves its name, so visit the boundary before skip_null.
template <typename Type, bool Tagged, typename Write, typename Before>
constexpr bool append_named_entries(std::string& output, const Type& value, Write write,
                                    Before before) {
  output.push_back('{');
  bool first = true;
  const auto emit = [&](std::string_view key, const auto& member) {
    if (!first) {
      output.push_back(',');
    }
    first = false;
    return write(key, member);
  };
  constexpr auto tag_key = tag_key_of(^^Type);
  constexpr auto tag = tag_of(^^Type).value_or("");
  bool pending = Tagged;
  const auto write_tag = [&] {
    if (!pending) {
      return true;
    }
    pending = false;
    return before(tag_key, emit) && emit(tag_key, tag);
  };
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    constexpr std::string_view key = field.key_view();
    if (key > tag_key && !write_tag()) {
      return false;
    }
    if (!before(key, emit)) {
      return false;
    }
    const auto& owner = declaring_object<field.path, field.depth>(value);
    bool present = true;
    if constexpr (field.omit_null) {
      present = owner.[:field.member:].has_value();
    }
    if (present && !emit(key, owner.[:field.member:])) {
      return false;
    }
  }
  if (!write_tag() || !before(std::nullopt, emit)) {
    return false;
  }
  output.push_back('}');
  return true;
}

template <typename Type, bool Tagged, typename Write, typename Reject>
constexpr bool append_object_entries(std::string& output, const Type& value,
                                     Write write, Reject reject) {
  if constexpr (has_extra_v<Type>) {
    auto entries = ordered_entries(extra_store(value));
    auto next = entries.begin();
    const auto flush = [&](const std::optional<std::string_view> before,
                           const auto& emit) {
      while (next != entries.end()) {
        const auto& [key, mapped] = *next;
        if (before && key >= *before) {
          if (key == *before) {
            return reject(key);
          }
          break;
        }
        if constexpr (alias_count_v<Type> != 0) {
          if (std::ranges::binary_search(decode_keys_v<Type>, std::string_view{key}, {},
                                         &input_key::key)) {
            return reject(key);
          }
        }
        if (!emit(key, mapped)) {
          return false;
        }
        ++next;
      }
      return true;
    };
    return append_named_entries<Type, Tagged>(output, value, write, flush);
  } else {
    return append_named_entries<Type, Tagged>(output, value, write,
                                              [](auto, const auto&) { return true; });
  }
}

// Stores member reflections rather than a second field_layout array: GCC 16 rejects
// define_static_array of consteval-only class elements with duplicate values.
template <typename Type>
inline constexpr auto declared_members_v =
    std::define_static_array(data_members_of(plain_type(^^Type)));

template <typename Variant>
inline constexpr auto alternatives_v =
    std::define_static_array(alternatives_of(^^Variant));

template <typename Enum>
inline constexpr auto declared_enumerators_v =
    std::define_static_array(std::meta::enumerators_of(^^Enum));

// Keep declaration order for schemas and diagnostics. Probe a power-of-2
// static table using FNV-1a and `& mask`, then compare names to resolve
// collisions. Min/max name length bounds work even on untrusted input.
template <typename Value, std::size_t Capacity> struct name_lookup {
  static constexpr std::size_t table_size = std::bit_ceil(Capacity * 2U + 1U);
  static constexpr std::size_t mask = table_size - 1U;

  struct entry {
    std::string_view name{};
    std::optional<Value> value{};
  };
  std::array<entry, table_size> entries{};
  std::size_t shortest{std::numeric_limits<std::size_t>::max()};
  std::size_t longest{};

  [[nodiscard]] constexpr std::size_t slot(const std::string_view key) const noexcept {
    std::uint32_t hash = 2166136261U;
    for (const char ch : key) {
      hash = (hash ^ static_cast<unsigned char>(ch)) * 16777619U;
    }
    auto i = static_cast<std::size_t>(hash) & mask;
    while (entries[i].value && entries[i].name != key) {
      i = (i + 1U) & mask;
    }
    return i;
  }

  consteval void insert(const std::string_view key, Value value) {
    shortest = std::min(shortest, key.size());
    longest = std::max(longest, key.size());
    entries[slot(key)] = {.name = key, .value = value};
  }

  [[nodiscard]] constexpr std::optional<Value>
  find(const std::string_view key) const noexcept {
    if (key.size() < shortest || key.size() > longest) {
      return std::nullopt;
    }
    return entries[slot(key)].value;
  }
};

template <typename Enum>
[[nodiscard]] constexpr std::optional<Enum>
find_enumerator(const std::string_view name) noexcept {
  if constexpr (declared_enumerators_v<Enum>.size() <= 4U) {
    template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
      constexpr std::string_view json_name = json_name_of(enumerator);
      if (name == json_name) {
        return [:enumerator:];
      }
    }
    return std::nullopt;
  } else {
    static constexpr auto names = [] consteval {
      name_lookup<Enum, declared_enumerators_v<Enum>.size()> index{};
      template for (constexpr std::meta::info enumerator :
                    declared_enumerators_v<Enum>) {
        index.insert(json_name_of(enumerator), [:enumerator:]);
      }
      return index;
    }();
    return names.find(name);
  }
}

consteval std::string_view quoted(std::string_view text);

// bool is a valid enum base but has no make_unsigned specialization.
template <typename Enum>
using enum_index_t = std::make_unsigned_t<
    std::conditional_t<std::same_as<std::underlying_type_t<Enum>, bool>, unsigned char,
                       std::underlying_type_t<Enum>>>;

// Dense contiguous enum lookup table when values span a small range.
template <typename Enum> struct enum_range {
  using underlying = std::underlying_type_t<Enum>;
  using unsigned_t = enum_index_t<Enum>;
  underlying min_value{};
  std::size_t span{};
  bool dense{};
};

template <typename Enum>
inline constexpr enum_range<Enum> enum_range_v = [] consteval {
  using underlying = std::underlying_type_t<Enum>;
  using unsigned_t = enum_index_t<Enum>;
  if constexpr (declared_enumerators_v<Enum>.empty()) {
    return enum_range<Enum>{};
  } else {
    underlying low = std::numeric_limits<underlying>::max();
    underlying high = std::numeric_limits<underlying>::lowest();
    template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
      constexpr auto v = std::to_underlying([:enumerator:]);
      if (v < low) {
        low = v;
      }
      if (v > high) {
        high = v;
      }
    }
    const auto diff = static_cast<std::size_t>(static_cast<unsigned_t>(
        static_cast<unsigned_t>(high) - static_cast<unsigned_t>(low)));
    const bool ok = diff < 256U && diff <= declared_enumerators_v<Enum>.size() * 2U;
    return enum_range<Enum>{
        .min_value = low,
        .span = ok ? diff + 1U : 0U,
        .dense = ok,
    };
  }
}();

template <typename Enum, bool Quoted>
inline constexpr auto dense_enum_names_v = [] consteval {
  using unsigned_t = enum_index_t<Enum>;
  constexpr auto info = enum_range_v<Enum>;
  std::array<std::string_view, info.span> table{};
  template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
    constexpr auto raw = std::to_underlying([:enumerator:]);
    constexpr auto idx = static_cast<std::size_t>(static_cast<unsigned_t>(
        static_cast<unsigned_t>(raw) - static_cast<unsigned_t>(info.min_value)));
    constexpr std::string_view name = json_name_of(enumerator);
    if constexpr (Quoted) {
      table[idx] = quoted(name);
    } else {
      table[idx] = name;
    }
  }
  return table;
}();

template <typename Enum, bool Quoted = false>
[[nodiscard]] constexpr std::string_view
lookup_enumerator_name(const Enum value) noexcept {
  constexpr auto info = enum_range_v<Enum>;
  if constexpr (info.dense) {
    using unsigned_t = enum_index_t<Enum>;
    const auto offset = static_cast<std::size_t>(
        static_cast<unsigned_t>(static_cast<unsigned_t>(std::to_underlying(value)) -
                                static_cast<unsigned_t>(info.min_value)));
    if (offset < info.span) {
      return dense_enum_names_v<Enum, Quoted>[offset];
    }
    return {};
  } else {
    template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
      if (value == [:enumerator:]) {
        if constexpr (Quoted) {
          return quoted(json_name_of(enumerator));
        } else {
          return json_name_of(enumerator);
        }
      }
    }
    return {};
  }
}

template <typename Enum>
[[nodiscard]] constexpr std::string_view
find_enumerator_name(const Enum value) noexcept {
  return lookup_enumerator_name<Enum, false>(value);
}

// The range constructor avoids GCC 16's ASan null checks on reflected strings.
consteval std::string owned_text(const std::string_view text) {
  return std::string(std::from_range, text);
}

consteval std::string display(const std::meta::info reflection) {
  return owned_text(std::meta::display_string_of(reflection));
}

consteval std::string_view static_string(const std::string& text) {
  return {std::define_static_string(text), text.size()};
}

consteval std::string_view quoted(const std::string_view text) {
  std::string literal{};
  append_json_string(literal, text);
  return static_string(literal);
}

consteval std::string_view joined_names(const std::vector<std::string_view>& names) {
  std::string text{};
  for (const auto entry : names) {
    if (!text.empty()) {
      text.append(", ");
    }
    text += owned_text(entry);
  }
  return static_string(text);
}

template <typename Integer>
consteval void append_decimal_integer(std::string& output, const Integer value) {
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

template <typename Type>
inline constexpr std::string_view literal_json_v = [] consteval {
  if constexpr (std::same_as<literal_scalar<Type>, std::string_view>) {
    return quoted(Type::value);
  } else if constexpr (std::same_as<literal_scalar<Type>, bool>) {
    return static_string(Type::value ? "true" : "false");
  } else {
    std::string text{};
    append_decimal_integer(text, Type::value);
    return static_string(text);
  }
}();

consteval std::string_view enumerator_names(const std::meta::info type) {
  std::vector<std::string_view> names{};
  for (const auto enumerator : std::meta::enumerators_of(plain_type(type))) {
    names.push_back(json_name_of(enumerator));
  }
  return joined_names(names);
}

consteval std::string_view tag_names(const std::meta::info variant) {
  std::vector<std::string_view> names{};
  for (const auto alternative : alternatives_of(variant)) {
    if (is_tagged_alternative(alternative)) {
      names.push_back(*tag_of(alternative));
    }
  }
  return joined_names(names);
}

struct kind_words {
  std::string_view name{};
  std::string_view phrase{};
};

consteval kind_words words_of(const alternative_kind kind) {
  switch (kind) {
  case alternative_kind::null:
    return {.name = "null", .phrase = "null"};
  case alternative_kind::boolean:
    return {.name = "boolean", .phrase = "a boolean"};
  case alternative_kind::integer:
    return {.name = "integer", .phrase = "an integer"};
  case alternative_kind::number:
    return {.name = "number", .phrase = "a number"};
  case alternative_kind::string:
    return {.name = "string", .phrase = "a string"};
  case alternative_kind::array:
    return {.name = "array", .phrase = "an array"};
  case alternative_kind::object:
    return {.name = "object", .phrase = "an object"};
  default:
    return {};
  }
}

consteval std::string_view accepted_kinds_reason(const std::meta::info variant) {
  std::vector<alternative_kind> kinds{};
  for (const auto alternative : alternatives_of(variant)) {
    if (const auto kind = alternative_kind_of(alternative);
        !std::ranges::contains(kinds, kind)) {
      kinds.push_back(kind);
    }
  }
  std::string text{"must be "};
  for (std::size_t index = 0; index < kinds.size(); ++index) {
    if (index != 0) {
      text += kinds.size() == 2 ? " or " : index + 1 == kinds.size() ? ", or " : ", ";
    }
    text += words_of(kinds[index]).phrase;
  }
  return static_string(text);
}

// Tagged and untagged forms of an aggregate have distinct schemas.
struct schema_node {
  std::meta::info type{};
  bool tagged{};

  bool operator==(const schema_node&) const = default;
};

consteval bool is_custom_keyword(const std::meta::info annotation) {
  return annotation_matches(annotation, ^^keyword) ||
         annotation_matches(annotation, ^^keyword_string);
}

// Count direct uses of each object form while finding recursive components. Each
// object is reflected once per walk even when many paths reach the same type.
struct schema_graph {
  struct entry {
    schema_node node{};
    std::size_t uses{1};
    bool active{true};
    bool recursive{};
  };

  std::vector<entry> nodes{};
  bool compact{};

  explicit consteval schema_graph(const bool share = false) : compact{share} {}

  consteval void add(const std::meta::info type) { visit_value(type); }

  consteval std::vector<schema_node>
  recursive_nodes(const std::optional<schema_node> root = {}) const {
    std::vector<schema_node> recursive{};
    // Preserve the original stack order in collision diagnostics.
    for (const auto& item : std::views::reverse(nodes)) {
      if (item.recursive && item.node != root) {
        recursive.push_back(item.node);
      }
    }
    return recursive;
  }

private:
  std::vector<std::size_t> stack{};

  // A custom keyword could change URI scope or refer to an inline location.
  consteval void check_scope(const std::meta::info entity) {
    if (compact &&
        std::ranges::any_of(std::meta::annotations_of(entity), is_custom_keyword)) {
      compact = false;
    }
  }

  consteval std::size_t visit_value(const std::meta::info type) {
    const auto plain = plain_type(type);
    switch (kind_of(plain)) {
    case value_kind::optional:
    case value_kind::indirect:
    case value_kind::sequence:
      return visit_value(element_of(plain));
    case value_kind::map:
      return visit_value(mapped_of(plain));
    case value_kind::tuple: {
      auto low = nodes.size();
      for (const auto element : std::meta::template_arguments_of(plain)) {
        low = std::min(low, visit_value(element));
      }
      return low;
    }
    case value_kind::variant: {
      auto low = nodes.size();
      for (const auto alternative : alternatives_of(plain)) {
        if (is_tagged_alternative(alternative)) {
          low = std::min(low, visit({.type = plain_type(alternative), .tagged = true}));
        } else if (alternative_kind_of(alternative) != alternative_kind::null) {
          low = std::min(low, visit_value(alternative));
        }
      }
      return low;
    }
    case value_kind::adapted:
      return visit_value(adapter_of(plain).wire);
    case value_kind::transparent: {
      const auto member = transparent_member_of(plain);
      check_scope(plain);
      check_scope(member);
      return visit_value(std::meta::type_of(member));
    }
    case value_kind::aggregate:
      return visit({.type = plain, .tagged = false});
    case value_kind::enumeration:
      check_scope(plain);
      return nodes.size();
    default:
      return nodes.size();
    }
  }

  // Tarjan's low link is the earliest active index reachable through this subtree.
  // A finished component cannot lead back to an active one.
  consteval std::size_t visit(const schema_node node) {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      auto& item = nodes[i];
      if (item.node == node) {
        ++item.uses;
        if (!item.active) {
          return nodes.size();
        }
        item.recursive = true;
        return i;
      }
    }
    const auto index = nodes.size();
    nodes.push_back({.node = node});
    stack.push_back(index);
    auto low = index;
    check_scope(node.type);
    for (const auto& field : declared_fields_of(node.type, true)) {
      check_scope(field.member);
      low = std::min(low, visit_value(std::meta::type_of(field.member)));
    }
    if (low == index) {
      while (stack.back() != index) {
        nodes[stack.back()].active = false;
        nodes[stack.back()].recursive = true;
        stack.pop_back();
      }
      nodes[index].active = false;
      stack.pop_back();
    }
    return low;
  }
};

consteval std::optional<schema_node> root_node(const std::meta::info type) {
  auto owned = owned_type(type);
  while (kind_of(owned) == value_kind::adapted) {
    owned = owned_type(adapter_of(owned).wire);
  }
  if (kind_of(owned) != value_kind::aggregate) {
    return std::nullopt;
  }
  return schema_node{.type = owned, .tagged = false};
}

// Canonical ASCII $defs key spelling (`[A-Za-z0-9_.-]+`), independent of compiler
// type formatting; collisions and non-ASCII/local types are rejected by checker.

using name_result = std::expected<std::string, std::string>;

consteval name_result class_name(std::meta::info type);
consteval name_result argument_name(std::meta::info argument);

consteval bool is_name_character(const char character) {
  return (character >= 'a' && character <= 'z') ||
         (character >= 'A' && character <= 'Z') ||
         (character >= '0' && character <= '9') || character == '_';
}

consteval name_result joined(name_result first, const std::string_view separator,
                             const name_result& second) {
  if (!first) {
    return first;
  }
  if (!second) {
    return second;
  }
  first->append(separator);
  first->append(*second);
  return first;
}

consteval std::string with_dot(std::string name) {
  name.push_back('.');
  return name;
}

consteval name_result identifier_name(const std::meta::info entity) {
  if (!std::meta::has_identifier(entity)) {
    return std::unexpected(display(entity) + " has no name");
  }
  std::string name{};
  for (const char character : std::meta::identifier_of(entity)) {
    if (!is_name_character(character)) {
      return std::unexpected(display(entity) +
                             " has a name that is not ASCII letters, digits, and '_'");
    }
    name.push_back(character);
  }
  return name;
}

consteval name_result scope_prefix(const std::meta::info entity) {
  const auto scope = std::meta::parent_of(entity);
  // Parenthesized for clang-format (does not understand ^^).
  if (scope == (^^::)) {
    return std::string{};
  }
  if (std::meta::is_function(scope)) {
    return std::unexpected(display(entity) +
                           " is local to a function; declare it in a namespace");
  }
  if (!std::meta::is_namespace(scope)) {
    return class_name(scope).transform(with_dot);
  }
  return joined(scope_prefix(scope), "",
                std::meta::has_identifier(scope) ? identifier_name(scope)
                                                 : name_result{"anonymous"})
      .transform(with_dot);
}

consteval name_result class_name(const std::meta::info type) {
  if (const auto model = patch_model_of(type); model != std::meta::info{}) {
    return joined("patch", "-", class_name(model));
  }
  const bool specialization = std::meta::has_template_arguments(type);
  auto name =
      joined(scope_prefix(type), "",
             identifier_name(specialization ? std::meta::template_of(type) : type));
  if (specialization) {
    for (const auto argument : std::meta::template_arguments_of(type)) {
      name = joined(std::move(name), "-", argument_name(argument));
    }
  }
  return name;
}

consteval name_result spelled_template(std::string word,
                                       const std::vector<std::meta::info>& arguments,
                                       const std::size_t count) {
  name_result name = std::move(word);
  for (std::size_t index = 0; index < count; ++index) {
    name = joined(std::move(name), "-", argument_name(arguments[index]));
  }
  return name;
}

consteval std::optional<name_result> container_name(const std::meta::info type) {
  if (!std::meta::has_template_arguments(type)) {
    return std::nullopt;
  }
  const auto arguments = std::meta::template_arguments_of(type);
  if (is_specialization_of(type, ^^std::optional)) {
    return spelled_template("optional", arguments, 1);
  }
  if (is_specialization_of(type, ^^std::array)) {
    return spelled_template("array", arguments, 2);
  }
  if (is_specialization_of(type, ^^std::inplace_vector)) {
    return spelled_template("inplace_vector", arguments, 2);
  }
  for (const auto& [container, word] :
       {std::pair{(^^std::variant), "variant"}, std::pair{(^^std::pair), "pair"},
        std::pair{(^^std::tuple), "tuple"}}) {
    if (is_specialization_of(type, container)) {
      return spelled_template(word, arguments, arguments.size());
    }
  }
  for (const auto& [container, word] :
       {std::pair{(^^std::vector), "vector"}, std::pair{(^^std::indirect), "indirect"},
        std::pair{(^^std::set), "set"},
        std::pair{(^^std::unordered_set), "unordered_set"}}) {
    if (is_specialization_of(type, container) &&
        type == std::meta::dealias(std::meta::substitute(container, {arguments[0]}))) {
      return spelled_template(word, arguments, 1);
    }
  }
  // Parenthesized for clang-format (does not understand ^^).
  for (const auto& [container, word] :
       {std::pair{(^^std::map), "map"}, std::pair{(^^std::flat_map), "flat_map"},
        std::pair{(^^std::unordered_map), "unordered_map"}}) {
    if (is_specialization_of(type, container) &&
        type == std::meta::dealias(
                    std::meta::substitute(container, {arguments[0], arguments[1]}))) {
      return spelled_template(word, arguments, 2);
    }
  }
  return std::nullopt;
}

consteval std::string leaf_name(const std::meta::info type) {
  for (const auto& [leaf, name] :
       {std::pair{(^^bool), "bool"}, std::pair{(^^char), "char"},
        std::pair{(^^wchar_t), "wchar_t"}, std::pair{(^^char8_t), "char8_t"},
        std::pair{(^^char16_t), "char16_t"}, std::pair{(^^char32_t), "char32_t"},
        std::pair{(^^float), "float"}, std::pair{(^^double), "double"},
        std::pair{(^^std::byte), "byte"},
        std::pair{plain_type(^^std::string), "string"}}) {
    if (type == leaf) {
      return name;
    }
  }
  if (std::meta::is_integral_type(type)) {
    return (std::meta::is_signed_type(type) ? "int" : "uint") +
           decimal(std::meta::size_of(type) * 8U);
  }
  return {};
}

// A literal spells its C++ scalar type and its value. A string spells letters
// and digits as themselves and every other byte, '_' included, as '_' and two
// hex digits, so distinct strings keep distinct names.
template <typename Literal> consteval std::string literal_spelling() {
  using Scalar = literal_scalar<Literal>;
  std::string name{"literal-"};
  if constexpr (std::same_as<Scalar, bool>) {
    name += Literal::value ? "bool-true" : "bool-false";
  } else if constexpr (std::same_as<Scalar, std::string_view>) {
    name += "string-";
    constexpr std::string_view digits = "0123456789abcdef";
    for (const char character : Literal::value) {
      if (character != '_' && is_name_character(character)) {
        name.push_back(character);
      } else {
        const auto byte = static_cast<unsigned char>(character);
        name.push_back('_');
        name.push_back(digits[byte >> 4U]);
        name.push_back(digits[byte & 15U]);
      }
    }
  } else if constexpr (std::is_signed_v<Scalar>) {
    name += leaf_name(^^Scalar) + "-";
    const auto value = static_cast<std::int64_t>(Literal::value);
    name += value < 0 ? "minus" + decimal(static_cast<std::uint64_t>(-(value + 1)) + 1U)
                      : decimal(static_cast<std::uint64_t>(value));
  } else {
    name += leaf_name(^^Scalar) + "-";
    name += decimal(static_cast<std::uint64_t>(Literal::value));
  }
  return name;
}

// A pointer and a size: constructing a string from a bare static pointer
// compares it with null, which sanitizer builds cannot evaluate at compile time.
template <typename Literal>
inline constexpr static_text literal_name_v = [] consteval {
  const auto text = literal_spelling<Literal>();
  return static_text{std::define_static_string(text), text.size()};
}();

consteval name_result type_name(const std::meta::info reflected) {
  const auto type = std::meta::dealias(reflected);
  const bool qualified = std::meta::is_reference_type(type) ||
                         std::meta::is_const_type(type) ||
                         std::meta::is_volatile_type(type);
  if (!qualified) {
    if (auto leaf = leaf_name(type); !leaf.empty()) {
      return leaf;
    }
    if (auto container = container_name(type)) {
      return *std::move(container);
    }
    if (kind_of(type) == value_kind::literal) {
      const auto name = std::meta::extract<static_text>(
          std::meta::substitute((^^literal_name_v), {type}));
      return owned_text({name.data, name.size});
    }
    // An adapted domain type is usually a class that is not an aggregate.
    if (std::meta::is_enum_type(type) ||
        (std::meta::is_class_type(type) && is_complete_class(type) &&
         (std::meta::is_aggregate_type(type) ||
          kind_of(type) == value_kind::adapted))) {
      return class_name(type);
    }
  }
  return std::unexpected(
      display(type) +
      " is not a type that a definition name spells; an argument type must be "
      "bool, a character or integer type, float, double, std::string, a "
      "std::optional, std::vector, std::inplace_vector, std::indirect, std::array, "
      "std::map, std::unordered_map, std::flat_map, std::set, std::unordered_set, "
      "std::pair, std::tuple, or std::variant of such types, an aggregate, an "
      "adapted class, a schemacpp::literal, or an enum");
}

template <auto Value>
inline constexpr std::int64_t signed_constant_v = static_cast<std::int64_t>(Value);

template <auto Value>
inline constexpr std::uint64_t unsigned_constant_v = static_cast<std::uint64_t>(Value);

consteval std::string signed_decimal(const std::int64_t value) {
  // Avoids signed overflow on INT64_MIN.
  return value < 0 ? "minus" + decimal(static_cast<std::uint64_t>(-(value + 1)) + 1U)
                   : decimal(static_cast<std::uint64_t>(value));
}

// Uses identifier_of (not json_name_of) to spell the C++ type.
consteval name_result enumerator_name(const std::meta::info constant) {
  for (const auto enumerator :
       std::meta::enumerators_of(std::meta::type_of(constant))) {
    if (std::meta::constant_of(enumerator) == constant) {
      return identifier_name(enumerator);
    }
  }
  return std::unexpected(display(constant) + " is not a declared enumerator");
}

consteval name_result constant_name(const std::meta::info constant) {
  const auto type = plain_type(std::meta::type_of(constant));
  if (type == (^^bool)) {
    return std::meta::extract<bool>(constant) ? "true" : "false";
  }
  if (std::meta::is_enum_type(type)) {
    return enumerator_name(constant);
  }
  if (std::meta::is_integral_type(type) &&
      std::meta::size_of(type) <= sizeof(std::uint64_t)) {
    // Parenthesized for clang-format (does not understand ^^).
    return std::meta::is_signed_type(type)
               ? signed_decimal(std::meta::extract<std::int64_t>(
                     std::meta::substitute((^^signed_constant_v), {constant})))
               : decimal(std::meta::extract<std::uint64_t>(
                     std::meta::substitute((^^unsigned_constant_v), {constant})));
  }
  return std::unexpected(display(constant) +
                         " is not a constant that a definition name spells; an "
                         "argument constant must be an integer, a bool, or an "
                         "enumerator");
}

consteval name_result argument_name(const std::meta::info argument) {
  if (std::meta::is_type(argument)) {
    return type_name(argument);
  }
  if (std::meta::is_value(argument)) {
    return constant_name(argument);
  }
  return std::unexpected(display(argument) + " is neither a type nor a constant");
}

consteval name_result definition_name(const schema_node node) {
  auto name = class_name(node.type);
  if (name && !node.tagged && tag_of(node.type).has_value()) {
    name->append("-untagged");
  }
  return name;
}

} // namespace schemacpp::detail
