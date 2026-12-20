#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <meta>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/annotation_rules.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/json_utf.hpp>
#include <schemacpp/detail/keywords.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace schemacpp::detail {

enum class value_family : std::uint8_t {
  supported,
  encodable,
  decodable,
};

consteval std::string at_path(const std::string& path, const std::string& text) {
  return path.empty() ? text : path + ": " + text;
}

inline constexpr std::string_view unstorable_reason =
    "must be default-constructible, move-constructible, and move-assignable";

consteval bool is_storable(const std::meta::info type) {
  return std::meta::is_default_constructible_type(type) &&
         std::meta::is_move_constructible_type(type) &&
         std::meta::is_move_assignable_type(type);
}

consteval bool is_qualified(const std::meta::info type) {
  const auto dealiased = std::meta::dealias(type);
  return std::meta::is_reference_type(dealiased) ||
         std::meta::is_const_type(dealiased) || std::meta::is_volatile_type(dealiased);
}

consteval std::string
definition_names_problem(const std::vector<schema_node>& definitions) {
  struct named_definition {
    std::string name{};
    std::meta::info type{};
  };
  std::vector<named_definition> named{};
  for (const auto node : definitions) {
    auto name = definition_name(node);
    if (!name) {
      return "the recursive type " + display(node.type) +
             ", which no schema definition name can spell: " + name.error();
    }
    named.push_back({.name = std::move(*name), .type = node.type});
  }
  std::ranges::sort(named, {}, &named_definition::name);
  for (std::size_t index = 1; index < named.size(); ++index) {
    if (named[index].name == named[index - 1].name) {
      return "the recursive types " + display(named[index - 1].type) + " and " +
             display(named[index].type) +
             ", which both map to the schema definition name \"" + named[index].name +
             "\"";
    }
  }
  return {};
}

// Decoding checks the texts that spell input keys, since a name or alias that
// is not UTF-8 can never match. Encoding fails only when it writes such a key.
// The schema family checks every text it writes.
consteval std::string annotation_text_problem(const annotation_set& annotations,
                                              const bool keys_only = false) {
  for (const auto annotation : annotations.values) {
    if (keys_only) {
      for (const auto text : {(^^name), (^^alias)}) {
        if (annotation_matches(annotation, text) &&
            !is_utf8(annotation_text(annotation))) {
          return own_annotation_name(annotation) + " contains invalid UTF-8";
        }
      }
    } else if (is_custom_keyword(annotation)) {
      if (!is_utf8(keyword_key(annotation)) ||
          (annotation_matches(annotation, ^^keyword_string) &&
           !is_utf8(keyword_text(annotation, ^^keyword_value_v)))) {
        return own_annotation_name(annotation) + " contains invalid UTF-8";
      }
    } else {
      for (const auto text :
           {(^^name), (^^alias), (^^description), (^^title), (^^format), (^^pattern),
            (^^tag), (^^tag_key), (^^tool)}) {
        if (annotation_matches(annotation, text) &&
            !is_utf8(annotation_text(annotation))) {
          return own_annotation_name(annotation) + " contains invalid UTF-8";
        }
      }
    }
  }
  return {};
}

struct duplicate {
  std::size_t left{};
  std::size_t right{};
  explicit constexpr operator bool() const { return left != right; }
};

// Keep the first conflicting pair in declaration order, even for multiple collisions.
template <typename Range, typename Key>
consteval duplicate first_duplicate(const Range& entries, Key key) {
  using Value = decltype(key(entries.front()));
  std::vector<std::pair<Value, std::size_t>> sorted{};
  sorted.reserve(entries.size());
  for (const auto& entry : entries) {
    sorted.emplace_back(key(entry), sorted.size());
  }
  std::ranges::sort(sorted);
  duplicate found{};
  for (std::size_t i = 1; i < sorted.size(); ++i) {
    if (sorted[i - 1].first == sorted[i].first &&
        (!found || sorted[i - 1].second < found.left)) {
      found = {sorted[i - 1].second, sorted[i].second};
    }
  }
  return found;
}

template <typename Enum>
inline constexpr duplicate duplicate_values_v =
    first_duplicate(std::meta::enumerators_of(^^Enum), [](std::meta::info entry) {
      return std::to_underlying(
          std::meta::extract<Enum>(std::meta::constant_of(entry)));
    });

// Returns empty string if valid, or diagnostic text for static_assert.
class value_checker {
public:
  explicit consteval value_checker(const value_family family) : family_{family} {}

  consteval std::string check_root(const std::meta::info type) {
    if (auto text = check_model(type); !text.empty()) {
      return text;
    }
    return family_ == value_family::supported ? check_definition_names(type)
                                              : std::string{};
  }

  consteval std::string check_model(const std::meta::info type) {
    if (auto text = check(type, {}); !text.empty()) {
      return text;
    }
    return check_recursion();
  }

  static consteval std::string check_definition_names(const std::meta::info type) {
    schema_graph graph{};
    graph.add(type);
    const auto reason =
        definition_names_problem(graph.recursive_nodes(root_node(type)));
    return reason.empty() ? std::string{} : problem({}, type, "has " + reason);
  }

  consteval std::string check_parameter(const annotation_set& annotations) {
    const auto parameter = annotations.entity;
    if (auto text = check_member_annotations(annotations, {}); !text.empty()) {
      return text;
    }
    if (auto text = check_root(std::meta::type_of(parameter)); !text.empty()) {
      return text;
    }
    const auto type = plain_type(std::meta::type_of(parameter));
    if (!std::meta::has_default_argument(parameter) &&
        !std::meta::is_default_constructible_type(type)) {
      return display(type) + " is not default-constructible for a synthesized tool "
                             "argument; use an initialized member of an argument "
                             "struct or supply a default argument";
    }
    if (annotations.values.empty()) {
      return {};
    }
    auto reason = constraint_problem(annotations);
    if (reason.empty()) {
      reason = validators_problem(annotations, constrained_type(parameter));
    }
    return reason;
  }

private:
  struct reached_aggregate {
    std::meta::info type{};
    std::string path{};
  };

  value_family family_;
  std::vector<reached_aggregate> reached_{};
  std::vector<std::meta::info> constructing_{};
  std::vector<std::meta::info> constructed_{};
  // Rejects transparent-only cycles (which lack an aggregate node for $defs).
  std::vector<std::meta::info> active_transparent_{};
  std::vector<std::meta::info> active_adapters_{};

  [[nodiscard]] consteval bool decodes() const {
    return family_ != value_family::encodable;
  }

  consteval std::string check(const std::meta::info reflected,
                              const std::string& path) {
    const auto type = plain_type(reflected);
    const auto kind = kind_of(type);
    if (kind == value_kind::adapted) {
      return check_adapter(type, path);
    }
    if (adapter_of(type).present) {
      return problem(path, type,
                     "has a schemacpp::adapter that conflicts with its "
                     "built-in interpretation; adapt a non-aggregate class");
    }
    if (kind == value_kind::unsupported) {
      return unsupported(reflected, path);
    }
    if (kind <= value_kind::enumeration) {
      return check_leaf(kind, reflected, path);
    }
    return check_composite(kind, type, path);
  }

  static consteval std::string problem(const std::string& path,
                                       const std::meta::info type,
                                       const std::string_view reason) {
    return at_path(path, display(type) + " " + owned_text(reason));
  }

  static consteval std::string member_path(const std::string& path,
                                           const std::meta::info owner,
                                           const std::meta::info member) {
    return (path.empty() ? display(owner) + "::" : path + ".") +
           owned_text(std::meta::identifier_of(member));
  }

  static consteval std::string field_name(const declared_field& field) {
    std::string name{};
    for (const auto flattened : field.path) {
      name += owned_text(std::meta::identifier_of(flattened));
      name.push_back('.');
    }
    return name + owned_text(std::meta::identifier_of(field.member));
  }

  static consteval std::string field_path(const std::string& path,
                                          const std::meta::info owner,
                                          const declared_field& field) {
    return (path.empty() ? display(owner) + "::" : path + ".") + field_name(field);
  }

  // Skips unnamed members on in-progress flattened classes until check_member runs.
  static consteval std::vector<declared_field>
  keyed_fields(const std::meta::info type, const bool include_extra = false) {
    auto fields = declared_fields_of(type, include_extra);
    std::erase_if(fields, [](const declared_field& field) {
      return !std::meta::has_identifier(field.member);
    });
    return fields;
  }

  static consteval std::string element_path(const std::string& path,
                                            const std::meta::info container) {
    return (path.empty() ? display(container) : path) + "[]";
  }

  static consteval std::string entry_path(const std::string& path,
                                          const std::meta::info map) {
    return (path.empty() ? display(map) : path) + "{}";
  }

  static consteval std::string alternative_path(const std::string& path,
                                                const std::meta::info alternative) {
    return path.empty() ? std::string{} : path + "<" + display(alternative) + ">";
  }

  consteval std::string check_leaf(const value_kind kind, const std::meta::info shown,
                                   const std::string& path) const {
    switch (kind) {
    case value_kind::string_view:
      return family_ == value_family::encodable
                 ? std::string{}
                 : problem(path, shown,
                           "is encode-only borrowed text; decoding and schemas "
                           "take std::string");
    case value_kind::bytes_view:
      if (family_ != value_family::encodable) {
        return problem(path, shown,
                       "is encode-only borrowed bytes; decoding and schemas "
                       "take std::vector<std::byte>");
      }
      return std::meta::is_volatile_type(element_of(plain_type(shown)))
                 ? problem(path, element_of(plain_type(shown)),
                           "is a volatile span element")
                 : std::string{};
    case value_kind::enumeration:
      return check_enum(plain_type(shown), path);
    default:
      return {};
    }
  }

  // `shown` preserves top-level aliases; GCC's type_of dealiases member types.
  static consteval std::string unsupported(const std::meta::info shown,
                                           const std::string& path) {
    const auto type = plain_type(shown);
    if (std::meta::is_integral_type(type)) {
      if (!is_character_type(type)) {
        return problem(path, shown, "is wider than 64 bits");
      }
      // int8_t/uint8_t alias signed/unsigned char.
      return problem(path, shown,
                     type == (^^signed char) || type == (^^unsigned char)
                         ? "is a character type, as std::int8_t and std::uint8_t "
                           "are; use std::int16_t or std::uint16_t for a number"
                         : "is a character type; use std::string for text or a "
                           "fixed-width integer of at least 16 bits for a number");
    }
    if (std::meta::is_union_type(type)) {
      return problem(path, shown,
                     "is a union; use a tagged std::variant of aggregates");
    }
    if (is_map_template(type)) {
      return problem(path, shown,
                     "has a key type other than std::string; a JSON object's keys "
                     "are strings");
    }
    if (is_specialization_of(type, ^^std::multimap) ||
        is_specialization_of(type, ^^std::unordered_multimap)) {
      return problem(path, shown,
                     "can hold one key more than once, which a JSON object cannot; "
                     "use std::map or std::unordered_map");
    }
    if (std::meta::is_class_type(type) && !is_complete_class(type)) {
      return problem(path, shown, "is an incomplete type");
    }
    return problem(path, shown, "is not a supported reflected value");
  }

  consteval std::string check_enum(const std::meta::info type,
                                   const std::string& path) const {
    if (type == (^^std::byte)) {
      return problem(path, type,
                     "is a single byte; use std::vector<std::byte> for "
                     "base64-encoded binary data");
    }
    if (!std::meta::is_scoped_enum_type(type)) {
      return problem(path, type, "is an unscoped enum; reflected enums are enum class");
    }
    const annotation_set annotations{type, on_enum};
    if (auto text = check_enum_annotations(annotations, path); !text.empty()) {
      return text;
    }
    if (annotations.duplicate<^^rename_all>()) {
      return problem(path, type, "has more than one schemacpp::rename_all annotation");
    }
    if (annotations.duplicate<^^description>()) {
      return problem(path, type, "has more than one schemacpp::description annotation");
    }
    if (auto text = schema_annotations_problem(annotations); !text.empty()) {
      return problem(path, type, text);
    }
    const auto enumerators = std::meta::enumerators_of(type);
    if (enumerators.empty()) {
      return problem(path, type, "has no enumerators");
    }
    for (const auto enumerator : enumerators) {
      const annotation_set entry{enumerator, on_enumerator};
      if (auto text = schema_text_problem(entry); !text.empty()) {
        return problem(path, enumerator, text);
      }
      if (auto text = check_enumerator_annotations(entry, path); !text.empty()) {
        return text;
      }
    }
    const auto values = std::meta::extract<duplicate>(
        std::meta::substitute((^^duplicate_values_v), {type}));
    const auto conflict = values ? values : first_duplicate(enumerators, json_name_of);
    if (!conflict) {
      return {};
    }
    const auto left = enumerators[conflict.left];
    const auto right = enumerators[conflict.right];
    return problem(path, type,
                   "has enumerators " + owned_text(std::meta::identifier_of(left)) +
                       " and " + owned_text(std::meta::identifier_of(right)) +
                       (values ? " with one value, so that value has no single name"
                               : " that both map to the JSON string \"" +
                                     owned_text(json_name_of(left)) + "\""));
  }

  consteval std::string schema_text_problem(const annotation_set& annotations) const {
    switch (family_) {
    case value_family::supported:
      return annotation_text_problem(annotations);
    case value_family::decodable:
      return annotation_text_problem(annotations, true);
    default:
      return {};
    }
  }

  consteval std::string
  schema_annotations_problem(const annotation_set& annotations) const {
    auto text = schema_text_problem(annotations);
    return text.empty() ? extra_keywords_problem(annotations) : text;
  }

  static consteval std::string check_enum_annotations(const annotation_set& annotations,
                                                      const std::string& path) {
    if (annotations.misplaced != std::meta::info{}) {
      return problem(path, annotations.entity,
                     "carries " + own_annotation_name(annotations.misplaced) +
                         ", which does not apply to enums; an enum takes only "
                         "schemacpp::rename_all, description, title, format, "
                         "deprecated, keyword, and keyword_string");
    }
    return {};
  }

  static consteval std::string
  check_enumerator_annotations(const annotation_set& annotations,
                               const std::string& path) {
    const auto enumerator = annotations.entity;
    if (annotations.duplicate<^^name>()) {
      return problem(path, enumerator, "has more than one schemacpp::name annotation");
    }
    if (annotations.duplicate<^^title>()) {
      return problem(path, enumerator, "has more than one schemacpp::title annotation");
    }
    if (annotations.misplaced != std::meta::info{}) {
      return problem(path, enumerator,
                     "carries " + own_annotation_name(annotations.misplaced) +
                         ", which does not apply to enumerators; an enumerator "
                         "takes only schemacpp::name and schemacpp::title");
    }
    return {};
  }

  consteval std::string check_adapter(const std::meta::info type,
                                      const std::string& path) const {
    if (std::ranges::contains(active_adapters_, type)) {
      return problem(path, type, "has a cyclic schemacpp::adapter wire_type");
    }
    for (const auto annotation : std::meta::annotations_of(type)) {
      if (const auto name = own_annotation_name(annotation); !name.empty()) {
        return problem(
            path, type,
            "carries " + name +
                " on an adapted type; put schema annotations and constraints "
                "on adapter::wire_type");
      }
    }
    const auto info = adapter_of(type);
    if (info.wire == std::meta::info{}) {
      return problem(path, type, "needs a complete, unqualified adapter::wire_type");
    }
    if (!info.from_wire) {
      return problem(path, type,
                     "needs adapter::from_wire(wire_type) returning Result<T>");
    }
    if (!info.to_wire) {
      return problem(path, type,
                     "needs adapter::to_wire(const T&) returning Result<wire_type>");
    }
    if (decodes() && (!std::meta::is_move_constructible_type(type) ||
                      !std::meta::is_move_assignable_type(type))) {
      return problem(path, type, "must be move-constructible and move-assignable");
    }
    // Check the representation independently, even for encode-only callers.
    // Its aggregates may be recursive, but a chain of conversions must end.
    value_checker wire{value_family::supported};
    wire.active_adapters_ = active_adapters_;
    wire.active_adapters_.push_back(type);
    if (auto reason = wire.check_root(info.wire); !reason.empty()) {
      return problem(path, type, "has an invalid adapter::wire_type: " + reason);
    }
    return {};
  }

  consteval std::string check_tuple(const std::meta::info type, const std::string& path,
                                    const bool filled) {
    std::size_t index = 0;
    for (const auto item : std::meta::template_arguments_of(type)) {
      const auto slot =
          (path.empty() ? display(type) : path) + "[" + decimal(index++) + "]";
      if (std::meta::is_volatile_type(std::meta::remove_reference(item)) ||
          (decodes() && is_qualified(item))) {
        return problem(slot, item, "is a cv-qualified or reference tuple element");
      }
      auto reason = filled ? check_filled(item, slot) : check(item, slot);
      if (!reason.empty()) {
        return reason;
      }
    }
    return {};
  }

  consteval std::string check_sequence(const std::meta::info type,
                                       const std::string& path) {
    const auto element = element_of(type);
    if (sequence_kind_of(type) == sequence_kind::borrowed) {
      if (decodes()) {
        return problem(path, type,
                       "is an encode-only borrowed span; decoding and schemas take "
                       "std::vector or std::array");
      }
      return std::meta::is_volatile_type(element)
                 ? problem(path, element, "is a volatile span element")
                 : check(element, element_path(path, type));
    }
    if (decodes() && !is_storable(type)) {
      return problem(path, type, unstorable_reason);
    }
    if (is_qualified(element)) {
      return problem(path, type, "has a cv-qualified or reference element");
    }
    if (is_specialization_of(type, ^^std::vector) && plain_type(element) == (^^bool)) {
      return problem(path, type,
                     "has no addressable elements. Use std::inplace_vector<bool, N> "
                     "for up to N flags, std::array<bool, N> for exactly N, or "
                     "std::vector<std::uint16_t> for a dynamic list of numbers");
    }
    return check(element, element_path(path, type));
  }

  consteval std::string check_map(const std::meta::info type, const std::string& path) {
    const auto mapped = mapped_of(type);
    if (is_qualified(mapped)) {
      return problem(path, type, "has a cv-qualified or reference mapped type");
    }
    // flat_map iterators promise references. Packed vector<bool> storage
    // cannot supply a bool&, and a const bool& can refer to a temporary.
    if (plain_type(mapped) == (^^bool)&&is_specialization_of(type, ^^std::flat_map) &&
        is_specialization_of(std::meta::template_arguments_of(type)[4],
                             ^^std::vector)) {
      return problem(path, type,
                     "has no addressable mapped values in std::vector<bool>. "
                     "Use std::map<std::string, bool> or std::deque<bool> "
                     "as the mapped container");
    }
    return check(mapped, entry_path(path, type));
  }

  consteval std::string check_composite(const value_kind kind,
                                        const std::meta::info type,
                                        const std::string& path) {
    if (kind == value_kind::aggregate) {
      return check_aggregate(type, path);
    }
    if (kind == value_kind::transparent) {
      return check_transparent(type, path);
    }
    if (kind == value_kind::sequence) {
      return check_sequence(type, path);
    }
    if (kind == value_kind::tuple) {
      return check_tuple(type, path, false);
    }
    if (decodes() && !is_storable(type)) {
      return problem(path, type, unstorable_reason);
    }
    if (kind == value_kind::variant) {
      return check_variant(type, path);
    }
    if (kind == value_kind::map) {
      return check_map(type, path);
    }
    const auto element = element_of(type);
    if (is_qualified(element)) {
      return problem(path, type, "has a cv-qualified or reference element");
    }
    if (kind == value_kind::optional) {
      return check_optional(type, element, path);
    }
    return kind_of(element) == value_kind::optional
               ? problem(path, type,
                         "nests std::optional inside std::indirect; "
                         "std::optional<std::indirect<T>> is the nullable form")
               : check(element, path);
  }

  consteval std::string check_optional(const std::meta::info type,
                                       const std::meta::info element,
                                       const std::string& path) {
    if (kind_of(element) == value_kind::optional) {
      return problem(path, type,
                     "nests std::optional directly; one optional layer is the only "
                     "nullable form");
    }
    // Diagnose invalid wrappers before testing whether their wire type can be null.
    if (auto text = check(element, path); !text.empty()) {
      return text;
    }
    const auto owned = unwrap_transparent(element, true);
    if (kind_of(owned) == value_kind::optional) {
      return problem(path, type,
                     "holds an adapted value whose wire_type is already nullable");
    }
    if (kind_of(owned) == value_kind::variant &&
        alternative_of_kind(owned, alternative_kind::null) != std::meta::info{}) {
      return problem(
          path, type,
          "holds a variant with a std::monostate alternative, so null would be "
          "both the empty optional and that alternative; keep one of the two");
    }
    return {};
  }

  consteval std::string check_transparent_annotations(const std::meta::info type,
                                                      const std::string& path) {
    const annotation_set annotations{type, on_wrapper};
    if (annotations.duplicate<^^transparent_t>()) {
      return problem(path, type, "has more than one schemacpp::transparent annotation");
    }
    if (annotations.has_class_annotation() || annotations.has<^^rename_all>() ||
        annotations.has<^^skip_null_t>() || annotations.has<^^default_on_error_t>()) {
      return problem(path, type,
                     "carries schemacpp::transparent together with an object "
                     "annotation (tag, tag_key, default_tag, ignore_unknown, "
                     "rename_all, skip_null, or default_on_error)");
    }
    return check_common_annotations(annotations, path);
  }

  static consteval std::string
  check_transparent_member(const std::meta::info type,
                           const annotation_set& annotations, const std::string& path) {
    const auto member = annotations.entity;
    const auto here =
        std::meta::has_identifier(member) ? member_path(path, type, member) : path;
    if (annotations.has<^^skip_t>() || annotations.has<^^extra_t>()) {
      return at_path(
          here,
          "a transparent member cannot carry schemacpp::skip or schemacpp::extra");
    }
    if (annotations.has<^^alias>()) {
      return at_path(here,
                     "a transparent member has no input key for schemacpp::alias");
    }
    if (annotations.has<^^name>() || annotations.has<^^flatten_t>() ||
        annotations.has<^^skip_null_t>() || annotations.has<^^emit_null_t>()) {
      return at_path(here,
                     "is the sole member of a schemacpp::transparent wrapper and "
                     "cannot carry schemacpp::name, flatten, skip_null, or emit_null");
    }
    if (annotations.has<^^default_on_error_t>()) {
      return at_path(here,
                     "is the sole member of a schemacpp::transparent wrapper and "
                     "cannot carry schemacpp::default_on_error; put "
                     "schemacpp::default_on_error on a member of this wrapper's type "
                     "instead");
    }
    if (kind_of(std::meta::type_of(member)) == value_kind::optional) {
      return at_path(here, "is a std::optional, which the sole member of a "
                           "schemacpp::transparent wrapper cannot be; hold the value "
                           "itself, and write std::optional<" +
                               display(type) + "> where it may be null");
    }
    return {};
  }

  consteval std::string check_transparent(const std::meta::info type,
                                          const std::string& path) {
    if (std::ranges::contains(active_transparent_, type)) {
      return problem(path, type,
                     "is a recursive transparent wrapper; only plain aggregates can be "
                     "recursive");
    }
    if (std::ranges::contains(reached_, type, &reached_aggregate::type)) {
      return {};
    }
    if (!std::meta::bases_of(type, std::meta::access_context::unchecked()).empty()) {
      return problem(path, type, "has a base class");
    }
    if (auto text = check_transparent_annotations(type, path); !text.empty()) {
      return text;
    }
    const auto members = all_members_of(type);
    if (members.size() != 1U) {
      return problem(path, type,
                     "carries schemacpp::transparent, so it must declare exactly one "
                     "data member");
    }
    const annotation_set annotations{members.front(), on_member};
    if (auto text = check_transparent_member(type, annotations, path); !text.empty()) {
      return text;
    }
    active_transparent_.push_back(type);
    reached_.push_back({.type = type, .path = path});
    auto text = check_member(type, annotations, path);
    active_transparent_.pop_back();
    if (!text.empty()) {
      return text;
    }
    return decodes() && !is_storable(type) ? problem(path, type, unstorable_reason)
                                           : std::string{};
  }

  consteval std::string check_aggregate(const std::meta::info type,
                                        const std::string& path) {
    if (std::ranges::contains(reached_, type, &reached_aggregate::type)) {
      return {};
    }
    if (!std::meta::bases_of(type, std::meta::access_context::unchecked()).empty()) {
      return problem(path, type, "has a base class");
    }
    if (auto text = check_class_annotations(type, path); !text.empty()) {
      return text;
    }
    const auto saved_transparent = std::exchange(active_transparent_, {});
    reached_.push_back({.type = type, .path = path});
    for (const auto member : all_members_of(type)) {
      if (auto text = check_member(type, {member, on_member}, path); !text.empty()) {
        active_transparent_ = saved_transparent;
        return text;
      }
    }
    active_transparent_ = saved_transparent;
    // Checked after members so const members report before unstorable.
    if (decodes() && !is_storable(type)) {
      return problem(path, type, unstorable_reason);
    }
    return check_keys(type, path);
  }

  static consteval std::string
  check_class_tag_annotations(const annotation_set& annotations,
                              const std::string& path) {
    const auto type = annotations.entity;
    if (annotations.duplicate<^^tag>()) {
      return problem(path, type, "has more than one schemacpp::tag annotation");
    }
    if (annotations.duplicate<^^tag_key>()) {
      return problem(path, type, "has more than one schemacpp::tag_key annotation");
    }
    if (!annotations.has<^^tag>()) {
      if (annotations.has<^^tag_key>()) {
        return problem(path, type,
                       "carries schemacpp::tag_key without a schemacpp::tag, "
                       "whose key it names");
      }
      if (annotations.has<^^default_tag_t>()) {
        return problem(path, type,
                       "carries schemacpp::default_tag without a schemacpp::tag, "
                       "which it makes the tag of an object that has none");
      }
    }
    return {};
  }

  static consteval std::string
  check_class_misplaced_annotations(const annotation_set& annotations,
                                    const std::string& path) {
    if (annotations.misplaced == std::meta::info{}) {
      return {};
    }
    const auto type = annotations.entity;
    if (annotations.has<^^name>() || annotations.has<^^emit_null_t>()) {
      return problem(path, type,
                     "carries schemacpp::name or emit_null, which apply to "
                     "data members");
    }
    if (annotations.has<^^flatten_t>()) {
      return problem(path, type,
                     "carries schemacpp::flatten, which applies to data members");
    }
    if (annotations.has<^^tool>()) {
      return problem(path, type, "carries schemacpp::tool, which applies to functions");
    }
    if (annotations.has<^^validator_t>()) {
      return problem(path, type,
                     "carries schemacpp::validator, which applies to member functions "
                     "of a class; use schemacpp::check<&fn> on the class itself");
    }
    if (is_constraint(annotations.misplaced)) {
      return problem(path, type,
                     "carries " + owned_text(constraint_name(annotations.misplaced)) +
                         ", which applies to data members");
    }
    return problem(path, type,
                   "carries " + own_annotation_name(annotations.misplaced) +
                       ", which does not apply to classes");
  }

  consteval std::string check_class_annotations(const std::meta::info type,
                                                const std::string& path) {
    const annotation_set annotations{type, on_object};
    if (auto text = check_class_tag_annotations(annotations, path); !text.empty()) {
      return text;
    }
    if (annotations.duplicate<^^rename_all>()) {
      return problem(path, type, "has more than one schemacpp::rename_all annotation");
    }
    if (annotations.duplicate<^^default_on_error_t>()) {
      return problem(path, type,
                     "has more than one schemacpp::default_on_error annotation");
    }
    return check_common_annotations(annotations, path);
  }

  consteval std::string check_common_annotations(const annotation_set& annotations,
                                                 const std::string& path) const {
    const auto type = annotations.entity;
    if (annotations.duplicate<^^description>()) {
      return problem(path, type, "has more than one schemacpp::description annotation");
    }
    if (auto text = check_class_misplaced_annotations(annotations, path);
        !text.empty()) {
      return text;
    }
    auto reason = schema_annotations_problem(annotations);
    if (reason.empty()) {
      reason = validators_problem(annotations, type);
    }
    if (reason.empty()) {
      reason = member_validators_problem(type);
    }
    return reason.empty() ? reason : problem(path, type, reason);
  }

  static consteval std::string check_storage(const annotation_set& annotations,
                                             const std::string& here) {
    const bool internal = annotations.has<^^skip_t>();
    const auto marker = internal ? (^^skip_t) : (^^extra_t);
    const std::string label = internal ? "schemacpp::skip" : "schemacpp::extra";
    if (annotations.duplicate(marker)) {
      return at_path(here, "has more than one " + label + " annotation");
    }
    for (const auto annotation : annotations.values) {
      if (const auto other = own_annotation_name(annotation);
          !other.empty() && !annotation_matches(annotation, marker)) {
        return at_path(here, "cannot combine " + label + " with " + other);
      }
    }
    if (internal && !std::meta::has_default_member_initializer(annotations.entity)) {
      return at_path(here, "schemacpp::skip requires a default member initializer");
    }
    if (!internal &&
        !is_map_template(plain_type(std::meta::type_of(annotations.entity)))) {
      return at_path(here, "schemacpp::extra requires a std::map, std::flat_map "
                           "or std::unordered_map with std::string keys");
    }
    return {};
  }

  consteval std::string check_member(const std::meta::info owner,
                                     const annotation_set& annotations,
                                     const std::string& path) {
    const auto member = annotations.entity;
    if (!std::meta::has_identifier(member)) {
      return problem(path, owner, "has an unnamed member");
    }
    const auto here = member_path(path, owner, member);
    if (annotations.has<^^skip_t>() || annotations.has<^^extra_t>()) {
      if (auto reason = check_storage(annotations, here);
          !reason.empty() || annotations.has<^^skip_t>()) {
        return reason;
      }
    }
    const auto type = std::meta::dealias(std::meta::type_of(member));
    if (!std::meta::is_public(member)) {
      return at_path(here, "is not a public member");
    }
    if (std::meta::is_bit_field(member)) {
      return at_path(here, "is a bit-field");
    }
    if (decodes() && std::meta::is_reference_type(type)) {
      return at_path(here, "is a reference member, which decoding cannot assign");
    }
    if (std::meta::is_volatile_type(std::meta::remove_reference(type))) {
      return at_path(here, "is a volatile member");
    }
    if (decodes() && std::meta::is_const_type(type)) {
      return at_path(here, "is a const member, which decoding cannot assign");
    }
    if (auto text = check_member_annotations(annotations, here); !text.empty()) {
      return text;
    }
    return check_member_value(annotations, here);
  }

  consteval std::string check_member_value(const annotation_set& annotations,
                                           const std::string& here) {
    const auto member = annotations.entity;
    if (auto text = check(value_type_of(member), here); !text.empty()) {
      return text;
    }
    if (annotations.values.empty()) {
      return {};
    }
    auto reason = constraint_problem(annotations);
    if (reason.empty()) {
      reason = validators_problem(annotations, constrained_type(member));
    }
    return reason.empty() ? reason : at_path(here, reason);
  }

  static consteval std::string check_flattened(const annotation_set& annotations,
                                               const std::string& here) {
    if (!annotations.has<^^flatten_t>()) {
      return {};
    }
    const auto type = std::meta::type_of(annotations.entity);
    if (kind_of(type) != value_kind::aggregate) {
      return at_path(here, "carries schemacpp::flatten, which applies to members "
                           "of aggregate type, not to " +
                               display(type));
    }
    if (annotations.has<^^alias>()) {
      return at_path(here, "a flattened member has no input key for schemacpp::alias");
    }
    if (annotations.has<^^normalize_t>()) {
      return at_path(here,
                     "place schemacpp::normalize on the flattened class or its fields");
    }
    if (annotations.has<^^name>() || annotations.has<^^description>() ||
        annotations.has<^^check_t>()) {
      return at_path(here, "carries schemacpp::flatten together with "
                           "schemacpp::name, description, or check; a flattened "
                           "member has no JSON key or value of its own for them to "
                           "describe");
    }
    if (annotations.has<^^default_on_error_t>()) {
      return at_path(here, "carries schemacpp::flatten together with "
                           "schemacpp::default_on_error; a flattened member has no "
                           "JSON key or value of its own; annotate the fields of " +
                               display(type) + " instead");
    }
    if (annotations.duplicate<^^flatten_t>()) {
      return at_path(here, "has more than one schemacpp::flatten annotation");
    }
    if (const auto other = flattened_extra_annotation(annotations); !other.empty()) {
      return at_path(here, "carries schemacpp::flatten together with " + other +
                               "; a flattened member has no JSON key or schema "
                               "node of its own; annotate " +
                               display(type) + " or its fields instead");
    }
    return {};
  }

  // Every other schemacpp annotation would describe a key or schema node
  // that the flattened member does not have, and would be dropped. Value
  // constraints and null handling have their own diagnostics later.
  static consteval std::string
  flattened_extra_annotation(const annotation_set& annotations) {
    for (const auto annotation : annotations.values) {
      if (const auto other = public_annotation_name(annotation);
          !other.empty() && !annotation_matches(annotation, ^^flatten_t) &&
          !is_constraint(annotation) &&
          !annotation_matches(annotation, ^^skip_null_t) &&
          !annotation_matches(annotation, ^^emit_null_t)) {
        return other;
      }
    }
    return {};
  }

  static consteval std::string
  check_member_misplaced_annotations(const annotation_set& annotations,
                                     const std::string& here) {
    if (annotations.misplaced == std::meta::info{}) {
      return {};
    }
    if (annotations.has_class_annotation()) {
      return at_path(here, "carries schemacpp::tag, tag_key, default_tag, or "
                           "ignore_unknown, which apply to class types");
    }
    if (annotations.has<^^rename_all>()) {
      return at_path(here, "carries schemacpp::rename_all, which applies to "
                           "classes and enums; schemacpp::name gives one "
                           "member its key");
    }
    if (annotations.has<^^tool>()) {
      return at_path(here, "carries schemacpp::tool, which applies to "
                           "functions");
    }
    if (annotations.has<^^validator_t>()) {
      return at_path(here,
                     "carries schemacpp::validator, which applies to member functions "
                     "of a class; use schemacpp::check<&fn> on a data member");
    }
    if (annotations.has<^^transparent_t>()) {
      return at_path(here, "carries schemacpp::transparent, which applies to class "
                           "types");
    }
    return at_path(here, "carries " + own_annotation_name(annotations.misplaced) +
                             ", which does not apply to data members");
  }

  static consteval std::string
  required_default_on_error_problem(const std::meta::info member) {
    if (std::meta::is_nonstatic_data_member(member)) {
      return "is required on input, so schemacpp::default_on_error does not apply "
             "to it; give it a default member initializer or apply "
             "schemacpp::skip_null to a std::optional";
    }
    return "is required on input, so schemacpp::default_on_error does not apply to "
           "it; make it a std::optional with schemacpp::skip_null";
  }

  consteval std::string check_member_annotations(const annotation_set& annotations,
                                                 const std::string& here) {
    if (annotations.values.empty()) {
      return {};
    }
    const auto member = annotations.entity;
    if (auto text = check_flattened(annotations, here); !text.empty()) {
      return text;
    }
    if (annotations.duplicate<^^description>()) {
      return at_path(here, "a reflected member may have at most one "
                           "schemacpp::description annotation");
    }
    if (annotations.duplicate<^^name>()) {
      return at_path(here, "has more than one schemacpp::name annotation");
    }
    if (annotations.duplicate<^^default_on_error_t>()) {
      return at_path(here, "has more than one schemacpp::default_on_error annotation");
    }
    const bool omit = annotations.has<^^skip_null_t>();
    const bool emit = annotations.has<^^emit_null_t>();
    if ((omit || emit) && kind_of(value_type_of(member)) != value_kind::optional) {
      return at_path(here, "is not a std::optional, so skip_null and emit_null do not "
                           "apply to it");
    }
    if (omit && emit) {
      return at_path(here, "carries both skip_null and emit_null");
    }
    if (annotations.has<^^default_on_error_t>() && !is_optional_on_input(member)) {
      return at_path(here, required_default_on_error_problem(member));
    }
    if (auto text = check_member_misplaced_annotations(annotations, here);
        !text.empty()) {
      return text;
    }
    const auto reason = schema_annotations_problem(annotations);
    return reason.empty() ? reason : at_path(here, reason);
  }

  static consteval std::string check_keys(const std::meta::info type,
                                          const std::string& path) {
    auto fields = keyed_fields(type, true);
    const auto extra_count = std::erase_if(
        fields, [](const declared_field& field) { return is_extra(field.member); });
    if (extra_count > 1) {
      return problem(path, type,
                     "has more than one schemacpp::extra member after flattening");
    }
    if (extra_count != 0 && ignores_unknown(type)) {
      return problem(path, type,
                     "cannot combine schemacpp::extra with schemacpp::ignore_unknown");
    }
    const auto keys = accepted_keys(fields, &declared_field::member);
    if (const auto conflict =
            first_duplicate(keys, [](const input_key& entry) { return entry.key; })) {
      const auto& left = keys[conflict.left];
      const auto& right = keys[conflict.right];
      const auto name = owned_text(left.key);
      if (left.slot == right.slot) {
        return at_path(field_path(path, type, fields[left.slot]),
                       "accepts the JSON key \"" + name + "\" more than once");
      }
      return problem(path, type,
                     "has members " + field_name(fields[left.slot]) + " and " +
                         field_name(fields[right.slot]) +
                         " that both map to the JSON key \"" + name + "\"");
    }
    return {};
  }

  struct alt_summary {
    std::meta::info type{};
    alternative_kind kind{};
    bool tagged{};
    bool default_tagged{};
    bool aggregate{};
    std::string_view tag{};
    std::string_view tag_key{};
  };

  consteval std::string check_variant(const std::meta::info type,
                                      const std::string& path) {
    const auto alternatives = alternatives_of(type);
    std::vector<alt_summary> summaries{};
    summaries.reserve(alternatives.size());
    for (const auto alternative : alternatives) {
      if (auto text = check_alternative(type, alternative, path); !text.empty()) {
        return text;
      }
      const auto kind = alternative_kind_of(alternative);
      const bool aggregate = kind_of(alternative) == value_kind::aggregate;
      const auto tag_val = aggregate ? tag_of(alternative) : std::nullopt;
      const bool tagged = tag_val.has_value();
      summaries.push_back({
          .type = alternative,
          .kind = kind,
          .tagged = tagged,
          .default_tagged = tagged && is_default_tagged(alternative),
          .aggregate = aggregate,
          .tag = tag_val.value_or(std::string_view{}),
          .tag_key = tagged ? tag_key_of(alternative) : std::string_view{},
      });
    }
    for (std::size_t left = 0; left < summaries.size(); ++left) {
      for (std::size_t right = left + 1; right < summaries.size(); ++right) {
        if (const auto reason = shared_value_problem(summaries[left], summaries[right]);
            !reason.empty()) {
          return problem(path, type, reason);
        }
      }
    }
    return {};
  }

  static consteval std::string shared_value_problem(const alt_summary& left,
                                                    const alt_summary& right) {
    if (left.kind != right.kind) {
      return {};
    }
    const auto both = display(left.type) + " and " + display(right.type);
    if (left.tagged && right.tagged) {
      if (left.tag_key != right.tag_key) {
        return "has alternatives " + both + " that carry their tags under the keys \"" +
               owned_text(left.tag_key) + "\" and \"" + owned_text(right.tag_key) +
               "\"; the tagged alternatives of one variant name one "
               "schemacpp::tag_key";
      }
      if (left.default_tagged && right.default_tagged) {
        return "has alternatives " + both +
               " that both carry schemacpp::default_tag; an object without the "
               "tag is one alternative";
      }
      return left.tag == right.tag
                 ? "has alternatives " + both + " that share the tag \"" +
                       owned_text(left.tag) + "\""
                 : std::string{};
    }
    if (left.kind == alternative_kind::object && left.aggregate && right.aggregate) {
      const bool untagged_left = !left.tagged;
      return "has the alternative " + display(untagged_left ? left.type : right.type) +
             " without a schemacpp::tag annotation beside " +
             display(untagged_left ? right.type : left.type) +
             ", another JSON object; alternatives that are objects are told apart "
             "by their tags";
    }
    return "has alternatives " + both + " that share the JSON kind " +
           owned_text(words_of(left.kind).name) +
           "; the kind of a JSON value selects its alternative, and only "
           "aggregates that each carry a schemacpp::tag can share one";
  }

  static consteval std::string_view kindless_reason(const value_kind kind) {
    switch (kind) {
    case value_kind::json:
      return "holds a value of any JSON kind, so no kind selects it; a "
             "schemacpp::Json in the variant's place holds what the variant "
             "would";
    case value_kind::optional:
      return "is null or its value, so it has no one JSON kind; std::monostate "
             "is the alternative that is null";
    case value_kind::indirect:
      return "is a std::indirect, which a variant does not see through; an "
             "aggregate alternative can hold it as a member";
    case value_kind::variant:
      return "is a variant itself, so it has no one JSON kind; list its "
             "alternatives in this variant";
    default:
      return {};
    }
  }

  consteval std::string check_alternative(const std::meta::info variant,
                                          const std::meta::info alternative,
                                          const std::string& path) {
    const auto shown = "has the alternative " + display(alternative) + ", which ";
    if (is_qualified(alternative)) {
      return problem(path, variant,
                     shown + "is cv-qualified; an alternative is a plain value type");
    }
    const auto kind = alternative_kind_of(alternative);
    if (kind == alternative_kind::null) {
      return {};
    }
    if (const auto reason = kindless_reason(kind_of(unwrap_transparent(alternative)));
        kind == alternative_kind::none && !reason.empty()) {
      return problem(path, variant, shown + owned_text(reason));
    }
    const auto here = alternative_path(path, alternative);
    if (auto text = check(alternative, here); !text.empty()) {
      return text;
    }
    if (!is_tagged_alternative(alternative)) {
      return {};
    }
    const auto key = tag_key_of(alternative);
    const auto fields = keyed_fields(plain_type(alternative));
    for (const auto& input : accepted_keys(fields, &declared_field::member)) {
      if (input.key == key) {
        return at_path(field_path(here, plain_type(alternative), fields[input.slot]),
                       "has the JSON key \"" + owned_text(key) +
                           "\", which carries the variant's tag");
      }
    }
    return {};
  }

  // Assumes default-constructed members (reflection cannot read member initializers).
  consteval std::string check_recursion() {
    for (const auto& [type, path] : reached_) {
      if (auto text = check_construction(type, path); !text.empty()) {
        return text;
      }
    }
    return {};
  }

  consteval std::string check_construction(const std::meta::info type,
                                           const std::string& path) {
    if (std::ranges::contains(constructed_, type)) {
      return {};
    }
    if (std::ranges::contains(constructing_, type)) {
      return problem(path, type,
                     decodes() ? "contains itself through no std::optional, "
                                 "std::vector, or variant alternative after the "
                                 "first, so default-constructing it, as decoding "
                                 "does, never ends"
                               : "contains itself through no std::optional, "
                                 "std::vector, or variant, so every value of it is "
                                 "infinite or cyclic and cannot be JSON");
    }
    constructing_.push_back(type);
    // Decoding value-initializes every member, skipped state included, so an
    // eager ownership edge through a skipped member still never ends.
    for (const auto member : decodes() ? all_members_of(type) : data_members_of(type)) {
      const auto child = std::meta::type_of(member);
      if (kind_of(plain_type(child)) <= value_kind::enumeration) {
        continue;
      }
      if (auto text = check_filled(child, member_path(path, type, member));
          !text.empty()) {
        return text;
      }
    }
    constructing_.pop_back();
    constructed_.push_back(type);
    return {};
  }

  consteval std::string check_filled(const std::meta::info reflected,
                                     const std::string& path) {
    const auto type = plain_type(reflected);
    switch (kind_of(type)) {
    case value_kind::transparent:
    case value_kind::aggregate:
      return check_construction(type, path);
    case value_kind::indirect:
      return check_filled(element_of(type), path);
    case value_kind::tuple:
      return check_tuple(type, path, true);
    case value_kind::sequence:
      if (sequence_kind_of(type) == sequence_kind::exact && sequence_extent(type)) {
        return check_filled(element_of(type), element_path(path, type));
      }
      return {};
    case value_kind::variant: {
      if (!decodes()) {
        return {};
      }
      const auto first = alternatives_of(type).front();
      return check_filled(first, alternative_path(path, first));
    }
    default:
      return {};
    }
  }
};

// A successful model check covers both codec directions. A failure can be
// schema-specific, or the model may be encode-only. Keep those diagnostics exact.
template <typename Type>
inline constexpr std::string_view model_problem_v =
    static_string(value_checker{value_family::supported}.check_model(^^Type));

template <typename Type, value_family Family>
inline constexpr std::string_view value_problem_v = [] consteval -> std::string_view {
  if constexpr (Family == value_family::supported) {
    if constexpr (model_problem_v<Type>.empty()) {
      return static_string(value_checker::check_definition_names(^^Type));
    }
    return model_problem_v<Type>;
  } else if constexpr (model_problem_v<Type>.empty()) {
    return {};
  } else {
    return static_string(value_checker{Family}.check_model(^^Type));
  }
}();

// Reflected tool signatures reach the same cache through a structural view.
template <typename Type>
inline constexpr static_text supported_problem_v{
    value_problem_v<Type, value_family::supported>.data(),
    value_problem_v<Type, value_family::supported>.size()};

consteval std::string supported_problem(const std::meta::info type) {
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute((^^supported_problem_v), {type}));
  return owned_text({text.data, text.size});
}

consteval std::string parameter_value_problem(const annotation_set& annotations) {
  return value_checker{value_family::supported}.check_parameter(annotations);
}

consteval std::string tool_arguments_problem(const std::meta::info type) {
  if (is_qualified(type)) {
    return display(type) + " is cv-qualified or a reference; tool arguments are a "
                           "plain aggregate type";
  }
  if (kind_of(type) == value_kind::map) {
    return display(type) + " is a map, whose keys are data; tool arguments are a "
                           "plain aggregate, whose members name the arguments";
  }
  if (kind_of(type) == value_kind::transparent) {
    return display(type) + " is a transparent wrapper, not a JSON object; tool "
                           "arguments are a plain aggregate, whose members name the "
                           "arguments";
  }
  if (kind_of(type) != value_kind::aggregate) {
    return display(type) + " is not a plain aggregate; tool arguments decode from one "
                           "JSON object";
  }
  return supported_problem(type);
}

consteval std::string_view unsatisfied(const std::string_view subject,
                                       const std::string_view concept_name,
                                       const std::string_view reason) {
  if (reason.empty()) {
    return {};
  }
  return static_string(owned_text(subject) + " does not satisfy schemacpp::" +
                       owned_text(concept_name) + ": " + owned_text(reason));
}

template <typename Type> consteval std::string_view supported_diagnostic() {
  return unsatisfied(display(^^Type), "SupportedValue",
                     value_problem_v<Type, value_family::supported>);
}

template <typename Type> consteval std::string_view encodable_diagnostic() {
  return unsatisfied(display(^^Type), "Encodable",
                     value_problem_v<Type, value_family::encodable>);
}

template <typename Type> consteval std::string_view decodable_diagnostic() {
  return unsatisfied(display(^^Type), "Decodable",
                     is_qualified(^^Type)
                         ? display(^^Type) + " is cv-qualified or a reference; decode "
                                             "into the unqualified type"
                         : value_problem_v<Type, value_family::decodable>);
}

template <typename Type> consteval std::string_view tool_arguments_diagnostic() {
  return unsatisfied(display(^^Type), "ToolArguments", tool_arguments_problem(^^Type));
}

template <typename Type> consteval std::string_view keys_diagnostic() {
  if constexpr (kind_of(^^Type) == value_kind::transparent) {
    return static_string(display(^^Type) +
                         " is a transparent wrapper, so it has no JSON object keys");
  } else if constexpr (kind_of(^^Type) != value_kind::aggregate) {
    return static_string(display(^^Type) +
                         " is not a plain aggregate, so it has no JSON object keys");
  } else {
    return encodable_diagnostic<Type>();
  }
}

template <typename Type> consteval auto object_keys() {
  constexpr std::string_view problem = keys_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<std::string_view, 0>{};
  } else {
    constexpr auto fields = field_layouts_v<Type>;
    std::array<std::string_view, fields.size()> keys{};
    for (std::size_t index = 0; index < fields.size(); ++index) {
      keys[index] = fields[index].key_view();
    }
    return keys;
  }
}

template <typename Type> consteval auto object_field_members() {
  constexpr std::string_view problem = keys_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<std::meta::info, 0>{};
  } else {
    constexpr auto fields = field_layouts_v<Type>;
    std::array<std::meta::info, fields.size()> members{};
    // Uses transform instead of operator[]: empty std::array::operator[] is not
    // constexpr in libstdc++.
    std::ranges::transform(fields, members.begin(), &field_layout::member);
    return members;
  }
}

template <typename Type> consteval auto object_declaration_order() {
  constexpr std::string_view problem = keys_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<std::size_t, 0>{};
  } else {
    constexpr auto fields = field_layouts_v<Type>;
    std::array<std::size_t, fields.size()> order{};
    if constexpr (!fields.empty()) {
      for (std::size_t index = 0; index < fields.size(); ++index) {
        order[fields[index].declared_index] = index;
      }
    }
    return order;
  }
}

template <typename Type> consteval std::string_view tags_diagnostic() {
  if constexpr (kind_of(^^Type) != value_kind::variant) {
    return static_string(display(^^Type) + " is not a std::variant, so it has no tags");
  } else {
    if (const auto problem = encodable_diagnostic<Type>(); !problem.empty()) {
      return problem;
    }
    for (const auto alternative : alternatives_of(^^Type)) {
      if (!is_tagged_alternative(alternative)) {
        return static_string(display(^^Type) + " has the alternative " +
                             display(alternative) +
                             ", which carries no tag, so it does not have a tag "
                             "for every alternative");
      }
    }
    return {};
  }
}

template <typename Type> consteval auto variant_tags() {
  constexpr std::string_view problem = tags_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<std::string_view, 0>{};
  } else {
    constexpr auto alternatives = alternatives_v<Type>;
    std::array<std::string_view, alternatives.size()> tags{};
    for (std::size_t index = 0; index < alternatives.size(); ++index) {
      tags[index] = *tag_of(alternatives[index]);
    }
    return tags;
  }
}

template <typename Type> consteval std::string_view enumerators_diagnostic() {
  if constexpr (kind_of(^^Type) != value_kind::enumeration) {
    return static_string(display(^^Type) +
                         " is not an enum, so it has no enumerator names");
  } else {
    return encodable_diagnostic<Type>();
  }
}

template <typename Type> consteval auto enumerator_json_names() {
  constexpr std::string_view problem = enumerators_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<std::string_view, 0>{};
  } else {
    constexpr auto enumerators = declared_enumerators_v<Type>;
    std::array<std::string_view, enumerators.size()> names{};
    for (std::size_t index = 0; index < enumerators.size(); ++index) {
      names[index] = json_name_of(enumerators[index]);
    }
    return names;
  }
}

template <typename Type> struct expected_traits {
  static constexpr bool recognized = false;
};

template <typename Value> struct expected_traits<std::expected<Value, Error>> {
  static constexpr bool recognized = true;
  using value_type = Value;
};

consteval bool is_acknowledgment(const std::meta::info result) {
  const auto type = plain_type(result);
  return type == (^^void) || type == plain_type(^^Status);
}

consteval bool is_result_type(const std::meta::info result) {
  const auto type = plain_type(result);
  return is_specialization_of(type, ^^std::expected) &&
         plain_type(std::meta::template_arguments_of(type)[1]) == (^^Error);
}

consteval std::meta::info result_value_type(const std::meta::info result) {
  return is_result_type(result)
             ? std::meta::template_arguments_of(plain_type(result))[0]
             : result;
}

consteval std::string result_type_problem(const std::meta::info result) {
  if (std::meta::is_reference_type(result)) {
    return "the reference " + display(result) + "; a reflected tool returns a value";
  }
  if (is_acknowledgment(result)) {
    return {};
  }
  const auto reason = supported_problem(result_value_type(result));
  if (reason.empty()) {
    return {};
  }
  return display(result) +
         ", which is not void, schemacpp::Status, a SupportedValue, or a Result of "
         "one: " +
         reason;
}

template <typename Context>
concept with_context = !std::is_void_v<Context>;

template <typename Callable, typename Context, typename Args>
concept takes_context_first =
    with_context<Context> && std::invocable<const Callable&, const Context&, Args>;

// Concept prevents forming `const Context&` when Context is void.
template <typename Callable, typename Context, typename Args>
concept invocable_when_not_const =
    std::invocable<Callable&, Args> ||
    (with_context<Context> && std::invocable<Callable&, const Context&, Args>);

template <typename Callable, typename Context, typename Args>
consteval std::string not_invocable_problem(const std::string& handler) {
  if constexpr (invocable_when_not_const<Callable, Context, Args>) {
    return handler +
           " is invocable only when it is not const; a handler is called as const, "
           "so its call operator must be const, and state it changes must live "
           "outside it, such as behind a pointer it captures";
  } else if constexpr (with_context<Context>) {
    return handler + " is not invocable as (" + display(^^Args) + ") or as (" +
           display(^^const Context&) + ", " + display(^^Args) +
           "); a context parameter must come first";
  } else {
    return handler + " is not invocable as (" + display(^^Args) + ")";
  }
}

template <typename Callable, typename Args, typename Context>
consteval std::meta::info handler_return_type() {
  if constexpr (takes_context_first<Callable, Context, Args>) {
    return ^^std::invoke_result_t<const Callable&, const Context&, Args>;
  } else {
    return ^^std::invoke_result_t<const Callable&, Args>;
  }
}

template <typename Handler, typename Args, typename Context>
consteval std::string tool_handler_problem() {
  using Callable = std::decay_t<Handler>;
  const auto handler = display(std::meta::dealias(^^Callable));
  if constexpr (!std::constructible_from<Callable, Handler> ||
                !std::move_constructible<Callable>) {
    return handler + " cannot be stored: a handler must be move-constructible";
  } else if constexpr (takes_context_first<Callable, Context, Args> ||
                       std::invocable<const Callable&, Args>) {
    const auto reason =
        result_type_problem(handler_return_type<Callable, Args, Context>());
    return reason.empty() ? std::string{} : handler + " returns " + reason;
  } else {
    return not_invocable_problem<Callable, Context, Args>(handler);
  }
}

template <typename Handler, typename Args, typename Context>
consteval std::string_view tool_handler_diagnostic() {
  constexpr auto arguments = tool_arguments_diagnostic<Args>();
  if constexpr (!arguments.empty()) {
    return arguments;
  } else {
    return unsatisfied(display(std::meta::dealias(^^std::decay_t<Handler>)),
                       "ToolHandlerFor<" + display(^^Args) + ">",
                       tool_handler_problem<Handler, Args, Context>());
  }
}

} // namespace schemacpp::detail
