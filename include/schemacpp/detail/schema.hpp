#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <meta>
#include <optional>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/defaults.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/keywords.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/detail/strict.hpp>
#include <schemacpp/field_descriptor.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace schemacpp {

/// Which form of JSON Schema to generate.
enum class SchemaMode {
  /// References only recursive objects.
  standard,
  /// Also shares repeated submodels in local $defs.
  compact,
  /// For the strict modes of Claude and OpenAI. Every member is required, and
  /// what those modes have no keyword for is said in `description`. A type they
  /// cannot describe does not compile.
  strict,
};

} // namespace schemacpp

// Consteval JSON Schema generator. Each document owns its references and inline cache.
namespace schemacpp::detail {

struct schema_definition {
  schema_node node{};
  std::string name{};
  bool shared{};
};

struct schema_references {
  std::optional<schema_node> root{};
  std::vector<schema_definition> definitions{};
  // Inline schemas may contain references to this root. Never reuse them across roots.
  std::vector<std::pair<schema_node, std::string>> inlined{};
  bool strict{};
};

// Sorts keywords canonically; throws if reserved_keywords missed a collision.
consteval void append_schema_object(std::vector<char>& output,
                                    schema_keywords keywords) {
  std::ranges::sort(keywords, {}, &schema_keyword::key);
  if (std::ranges::adjacent_find(keywords, {}, &schema_keyword::key) !=
      keywords.end()) {
    throw std::meta::exception(u8"schema generation wrote one keyword twice", ^^::);
  }
  output.push_back('{');
  bool first = true;
  for (const auto& keyword : keywords) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, keyword.key);
    output.push_back(':');
    append_json_literal(output, keyword.value);
    first = false;
  }
  output.push_back('}');
}

consteval std::string string_value(const std::string_view text) {
  std::string literal{};
  append_json_string(literal, text);
  return literal;
}

template <typename Write>
consteval schema_keyword written_keyword(std::string key, const Write& write) {
  std::vector<char> value{};
  write(value);
  return {.key = std::move(key), .value = std::string(value.begin(), value.end())};
}

consteval void append_schema(std::vector<char>& output, std::meta::info type,
                             const schema_keywords& member,
                             const schema_keywords& value,
                             schema_references& references,
                             bool in_sequence_items = false);

// The last step for each schema, once it has all its keywords.
consteval void append_finished_schema(std::vector<char>& output,
                                      schema_keywords keywords,
                                      const schema_references& references) {
  append_schema_object(output, references.strict ? strict_keywords(std::move(keywords))
                                                 : std::move(keywords));
}

consteval void append_typed_schema(std::vector<char>& output,
                                   const std::string_view type,
                                   schema_keywords keywords,
                                   const schema_references& references) {
  keywords.push_back({.key = "type", .value = string_value(type)});
  append_finished_schema(output, std::move(keywords), references);
}

// Unsigned ints default to "minimum":0; C++ width limits are omitted (JS doubles). A
// strict schema states those of 16 bits, which ordinary numbers go past.
consteval void append_integer_schema(std::vector<char>& output,
                                     const std::meta::info type,
                                     schema_keywords keywords,
                                     const schema_references& references) {
  const bool narrow = references.strict && std::meta::size_of(type) == 2;
  const auto add_limit = [&](const bool lower, const std::string_view inclusive,
                             const std::string_view exclusive) {
    if (!std::ranges::contains(keywords, inclusive, &schema_keyword::key) &&
        !std::ranges::contains(keywords, exclusive, &schema_keyword::key)) {
      keywords.push_back(type_limit(type, lower));
    }
  };
  if (narrow || !std::meta::is_signed_type(type)) {
    add_limit(true, "minimum", "exclusiveMinimum");
  }
  if (narrow) {
    add_limit(false, "maximum", "exclusiveMaximum");
  }
  append_typed_schema(output, "integer", std::move(keywords), references);
}

consteval void append_enumerator_names(std::vector<char>& output,
                                       const std::meta::info type) {
  output.push_back('[');
  bool first = true;
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, json_name_of(enumerator));
    first = false;
  }
  output.push_back(']');
}

// Member-level keywords take precedence over class/enum-level keywords.
consteval void append_type_keywords(schema_keywords& keywords,
                                    const std::meta::info type) {
  if (const auto text = annotated_text(type, ^^description);
      text && !std::ranges::contains(keywords, std::string_view{"description"},
                                     &schema_keyword::key)) {
    keywords.push_back({.key = "description", .value = string_value(*text)});
  }
  for (auto& keyword : extra_keywords(type)) {
    if (!std::ranges::contains(keywords, keyword.key, &schema_keyword::key)) {
      keywords.push_back(std::move(keyword));
    }
  }
}

consteval bool has_titled_enumerators(const std::meta::info type) {
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (has_annotation(enumerator, ^^title)) {
      return true;
    }
  }
  return false;
}

consteval void append_titled_enumerators(std::vector<char>& output,
                                         const std::meta::info type) {
  output.push_back('[');
  bool first = true;
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (!first) {
      output.push_back(',');
    }
    schema_keywords entry{};
    entry.push_back({.key = "const", .value = string_value(json_name_of(enumerator))});
    if (const auto label = annotated_text(enumerator, ^^title)) {
      entry.push_back({.key = "title", .value = string_value(*label)});
    }
    append_schema_object(output, std::move(entry));
    first = false;
  }
  output.push_back(']');
}

// A strict schema has no place for an enumerator's title but the description.
consteval std::string enumerator_titles(const std::meta::info type) {
  std::string titles{};
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (const auto label = annotated_text(enumerator, ^^title)) {
      titles += (titles.empty() ? "" : ", ") +
                described_value(string_value(json_name_of(enumerator))) + " means " +
                described_value(string_value(*label));
    }
  }
  return titles;
}

consteval void append_enum_schema(std::vector<char>& output, const std::meta::info type,
                                  schema_keywords keywords,
                                  const schema_references& references,
                                  const bool in_sequence_items) {
  append_type_keywords(keywords, type);
  const bool titled = has_titled_enumerators(type);
  if (titled && references.strict) {
    describe(keywords, enumerator_titles(type));
  }
  // Titled enums use "oneOf", or "anyOf" directly under sequence "items" (MCP forms).
  if (titled && !references.strict) {
    keywords.push_back(written_keyword(in_sequence_items ? "anyOf" : "oneOf",
                                       [type](std::vector<char>& entries) {
                                         append_titled_enumerators(entries, type);
                                       }));
  } else {
    keywords.push_back(written_keyword("enum", [type](std::vector<char>& names) {
      append_enumerator_names(names, type);
    }));
  }
  append_typed_schema(output, "string", std::move(keywords), references);
}

consteval void append_sequence_schema(std::vector<char>& output,
                                      const std::meta::info type,
                                      schema_keywords keywords,
                                      schema_references& references) {
  keywords.push_back(written_keyword("items", [&](std::vector<char>& items) {
    append_schema(items, element_of(type), {}, {}, references, true);
  }));
  const auto kind = sequence_kind_of(type);
  if (kind == sequence_kind::exact && references.strict) {
    describe(keywords, fixed_size_rule(sequence_extent(type)));
    keywords.push_back(
        {.key = "minItems", .value = sequence_extent(type) == 0 ? "0" : "1"});
    return append_typed_schema(output, "array", std::move(keywords), references);
  }
  if (kind == sequence_kind::exact) {
    keywords.push_back({.key = "minItems", .value = decimal(sequence_extent(type))});
  }
  if (kind == sequence_kind::set) {
    keywords.push_back({.key = "uniqueItems", .value = "true"});
  }
  if ((kind == sequence_kind::bounded || kind == sequence_kind::exact) &&
      !std::ranges::contains(keywords, std::string_view{"maxItems"},
                             &schema_keyword::key)) {
    keywords.push_back({.key = "maxItems", .value = decimal(sequence_extent(type))});
  }
  append_typed_schema(output, "array", std::move(keywords), references);
}

consteval void append_tuple_schema(std::vector<char>& output,
                                   const std::meta::info type, schema_keywords keywords,
                                   schema_references& references) {
  const auto elements = std::meta::template_arguments_of(type);
  // JSON Schema requires a non-empty prefixItems list when present.
  if (!elements.empty()) {
    keywords.push_back(written_keyword("prefixItems", [&](std::vector<char>& prefix) {
      prefix.push_back('[');
      for (std::size_t index = 0; index < elements.size(); ++index) {
        if (index != 0) {
          prefix.push_back(',');
        }
        append_schema(prefix, elements[index], {}, {}, references);
      }
      prefix.push_back(']');
    }));
  }
  keywords.push_back({.key = "items", .value = "false"});
  keywords.push_back({.key = "minItems", .value = decimal(elements.size())});
  keywords.push_back({.key = "maxItems", .value = decimal(elements.size())});
  append_typed_schema(output, "array", std::move(keywords), references);
}

consteval void append_map_schema(std::vector<char>& output, const std::meta::info type,
                                 schema_keywords keywords,
                                 schema_references& references) {
  keywords.push_back(
      written_keyword("additionalProperties", [&](std::vector<char>& values) {
        append_schema(values, mapped_of(type), {}, {}, references);
      }));
  append_typed_schema(output, "object", std::move(keywords), references);
}

consteval void append_tag_property(std::vector<char>& output,
                                   const std::meta::info alternative) {
  append_json_string(output, tag_key_of(alternative));
  append_json_literal(output, ":{\"enum\":[");
  append_json_string(output, *tag_of(alternative));
  append_json_literal(output, "],\"type\":\"string\"}");
}

consteval schema_keywords member_keywords(const field_layout& field,
                                          const bool strict) {
  schema_keywords keywords{};
  if (const auto text = annotated_text(field.member, ^^description)) {
    keywords.push_back({.key = "description", .value = string_value(*text)});
  }
  // Suppress field default if an enclosing flattened member has its own initializer.
  const bool overridden = std::ranges::any_of(
      std::span{field.path, field.depth}, std::meta::has_default_member_initializer);
  if (!field.required && !field.omit_null && !overridden) {
    if (const auto text = default_of(field.member, strict); !text.empty()) {
      keywords.push_back({.key = "default", .value = owned_text(text)});
    }
  }
  return keywords;
}

consteval schema_keywords value_keywords(const std::meta::info member) {
  auto keywords = constraint_keywords(member);
  keywords.append_range(extra_keywords(member));
  return keywords;
}

consteval void append_field_schema(std::vector<char>& output, const field_layout& field,
                                   schema_references& references) {
  append_schema(output, value_type_of(field.member),
                member_keywords(field, references.strict), value_keywords(field.member),
                references);
}

// Fields arrive in declaration order. A tagged alternative's tag precedes them, so a
// model chooses the alternative before it writes what the alternative holds. A
// default_tag alternative keeps its tag property but omits tag_key from "required". A
// strict schema requires every property.
consteval void append_object_keys(std::vector<char>& output, const schema_node node,
                                  const std::span<const field_layout> fields,
                                  const bool required_only,
                                  schema_references& references) {
  const bool may_omit = required_only && !references.strict;
  bool first = true;
  const auto separate = [&output, &first] {
    if (!first) {
      output.push_back(',');
    }
    first = false;
  };
  if (node.tagged && !(may_omit && is_default_tagged(node.type))) {
    separate();
    if (required_only) {
      append_json_string(output, tag_key_of(node.type));
    } else {
      append_tag_property(output, node.type);
    }
  }
  for (const auto& field : fields) {
    if (may_omit && !field.required) {
      continue;
    }
    separate();
    append_json_string(output, field.key_view());
    if (!required_only) {
      output.push_back(':');
      append_field_schema(output, field, references);
    }
  }
}

// Each defaulted argument depends on its predecessor, transitively.
consteval void
append_argument_dependencies(schema_keywords& keywords,
                             const std::span<const field_layout> fields) {
  std::vector<const field_layout*> defaults{};
  for (const auto& field : fields) {
    if (field.depth == 0 && field.omit_null && is_defaulted_argument(field.member)) {
      defaults.push_back(&field);
    }
  }
  if (defaults.size() < 2) {
    return;
  }
  keywords.push_back(
      written_keyword("dependentRequired", [&](std::vector<char>& output) {
        schema_keywords dependencies{};
        for (std::size_t i = 1; i < defaults.size(); ++i) {
          dependencies.push_back(
              {.key = owned_text(defaults[i]->key_view()),
               .value = "[" + string_value(defaults[i - 1]->key_view()) + "]"});
        }
        append_schema_object(output, std::move(dependencies));
      }));
}

// extract() needs a structural type. A pointer and size let a reflected node
// reuse the codec's cached layouts.
struct field_span {
  const field_layout* data{};
  std::size_t size{};
};

template <typename Type>
inline constexpr field_span schema_fields_v{field_layouts_v<Type>.data(),
                                            field_layouts_v<Type>.size()};

// The codec caches fields in key order, the order encode writes. A schema lists them
// as they are declared, because a model writes an object's members in schema order.
consteval std::vector<field_layout> schema_fields_of(const std::meta::info type) {
  const auto sorted = std::meta::extract<field_span>(
      std::meta::substitute((^^schema_fields_v), {type}));
  std::vector<field_layout> declared(sorted.size);
  for (const auto& field : std::span{sorted.data, sorted.size}) {
    declared[field.declared_index] = field;
  }
  return declared;
}

// An input alias names a declared field, not an extension. Schemas advertise
// only canonical names, so keep aliases out of additionalProperties as a closed
// object does. Otherwise a caller could follow the schema and send a canonical
// name and its alias together, which decoding rejects as a conflict.
consteval void append_alias_exclusion(schema_keywords& keywords,
                                      const std::span<const field_layout> fields) {
  std::vector<std::string_view> aliases{};
  for (const auto& field : fields) {
    for (const auto annotation : std::meta::annotations_of(field.member)) {
      if (annotation_matches(annotation, ^^alias)) {
        aliases.push_back(annotation_text(annotation));
      }
    }
  }
  if (aliases.empty()) {
    return;
  }
  std::ranges::sort(aliases);
  std::string names{R"({"not":{"enum":[)"};
  for (std::size_t i = 0; i < aliases.size(); ++i) {
    if (i != 0) {
      names += ',';
    }
    names += string_value(aliases[i]);
  }
  names += "]}}";
  keywords.push_back({.key = "propertyNames", .value = std::move(names)});
}

consteval void append_object_schema(std::vector<char>& output, const schema_node node,
                                    schema_keywords keywords,
                                    schema_references& references,
                                    const bool shared = false) {
  if (!shared) {
    append_type_keywords(keywords, node.type);
  }
  const auto fields = schema_fields_of(node.type);
  if (!references.strict) {
    append_argument_dependencies(keywords, fields);
  }
  if (const auto member = extra_field_of(node.type).member;
      member != std::meta::info{}) {
    keywords.push_back(
        written_keyword("additionalProperties", [&](std::vector<char>& values) {
          append_schema(values, mapped_of(std::meta::type_of(member)), {}, {},
                        references);
        }));
    append_alias_exclusion(keywords, fields);
  } else {
    keywords.push_back({.key = "additionalProperties", .value = "false"});
  }
  keywords.push_back(written_keyword("properties", [&](std::vector<char>& properties) {
    properties.push_back('{');
    append_object_keys(properties, node, fields, false, references);
    properties.push_back('}');
  }));
  keywords.push_back(written_keyword("required", [&](std::vector<char>& required) {
    required.push_back('[');
    append_object_keys(required, node, fields, true, references);
    required.push_back(']');
  }));
  append_typed_schema(output, "object", std::move(keywords), references);
}

// Places member keywords beside "$ref" (JSON Schema 2019-09+) instead of "allOf".
consteval void append_reference(std::vector<char>& output,
                                const std::string_view target,
                                schema_keywords keywords) {
  keywords.push_back({.key = "$ref", .value = string_value(target)});
  append_schema_object(output, std::move(keywords));
}

consteval void append_node(std::vector<char>& output, const schema_node node,
                           schema_keywords keywords, schema_references& references) {
  if (references.root == node) {
    return append_reference(output, "#", std::move(keywords));
  }
  for (const auto& definition : references.definitions) {
    if (definition.node != node) {
      continue;
    }
    // Move metadata to the reference so member overrides still replace class values.
    if (definition.shared) {
      append_type_keywords(keywords, node.type);
    }
    return append_reference(output, "#/$defs/" + definition.name, std::move(keywords));
  }
  if (!keywords.empty()) {
    return append_object_schema(output, node, std::move(keywords), references);
  }
  for (const auto& [key, schema] : references.inlined) {
    if (key == node) {
      return append_json_literal(output, schema);
    }
  }
  const auto start = output.size();
  append_object_schema(output, node, {}, references);
  references.inlined.emplace_back(
      node, std::string(output.data() + start, output.size() - start));
}

consteval void append_alternatives(std::vector<char>& output,
                                   const std::meta::info variant,
                                   schema_references& references) {
  bool first = true;
  for (const auto alternative : alternatives_of(variant)) {
    if (!first) {
      output.push_back(',');
    }
    if (is_tagged_alternative(alternative)) {
      append_node(output, {.type = plain_type(alternative), .tagged = true}, {},
                  references);
    } else if (alternative_kind_of(alternative) == alternative_kind::null) {
      append_typed_schema(output, "null", {}, references);
    } else {
      append_schema(output, alternative, {}, {}, references);
    }
    first = false;
  }
}

// Joins null into a variant's "anyOf" instead of nesting; variant value keywords sit
// outside.
consteval void append_optional_schema(std::vector<char>& output,
                                      const std::meta::info type,
                                      schema_keywords member,
                                      const schema_keywords& value,
                                      schema_references& references) {
  const auto element = owned_type(element_of(type));
  member.push_back(written_keyword("anyOf", [&](std::vector<char>& schemas) {
    schemas.push_back('[');
    if (kind_of(element) == value_kind::variant) {
      append_alternatives(schemas, element, references);
    } else {
      append_schema(schemas, element, {}, value, references);
    }
    append_json_literal(schemas, ",{\"type\":\"null\"}]");
  }));
  if (kind_of(element) == value_kind::variant) {
    member.append_range(value);
  }
  append_finished_schema(output, std::move(member), references);
}

consteval void append_variant_schema(std::vector<char>& output,
                                     const std::meta::info type,
                                     schema_keywords keywords,
                                     schema_references& references) {
  keywords.push_back(written_keyword("anyOf", [&](std::vector<char>& schemas) {
    schemas.push_back('[');
    append_alternatives(schemas, type, references);
    schemas.push_back(']');
  }));
  append_finished_schema(output, std::move(keywords), references);
}

consteval void append_missing_keywords(schema_keywords& target,
                                       schema_keywords source) {
  for (auto& keyword : source) {
    if (!std::ranges::contains(target, keyword.key, &schema_keyword::key)) {
      target.push_back(std::move(keyword));
    }
  }
}

consteval void append_transparent_schema(std::vector<char>& output,
                                         const std::meta::info type,
                                         schema_keywords member, schema_keywords value,
                                         schema_references& references,
                                         const bool in_sequence_items = false) {
  const auto inner = transparent_member_of(type);
  const auto add_description = [&](const std::meta::info entity) {
    if (const auto text = annotated_text(entity, ^^description);
        text &&
        !std::ranges::contains(member, std::string_view{"description"},
                               &schema_keyword::key) &&
        !std::ranges::contains(value, std::string_view{"description"},
                               &schema_keyword::key)) {
      member.push_back({.key = "description", .value = string_value(*text)});
    }
  };
  add_description(type);
  add_description(inner);
  append_missing_keywords(value, extra_keywords(type));
  append_missing_keywords(value, value_keywords(inner));
  append_schema(output, value_type_of(inner), member, value, references,
                in_sequence_items);
}

template <typename Type>
inline constexpr static_text literal_text_v{literal_json_v<Type>.data(),
                                            literal_json_v<Type>.size()};

consteval void append_leaf_schema(std::vector<char>& output, const std::meta::info type,
                                  const value_kind kind, schema_keywords keywords,
                                  const schema_references& references,
                                  const bool in_sequence_items) {
  switch (kind) {
  case value_kind::boolean:
    return append_typed_schema(output, "boolean", std::move(keywords), references);
  case value_kind::integer:
    return append_integer_schema(output, type, std::move(keywords), references);
  case value_kind::floating:
    return append_typed_schema(output, "number", std::move(keywords), references);
  case value_kind::string:
    return append_typed_schema(output, "string", std::move(keywords), references);
  case value_kind::bytes:
    keywords.push_back({.key = "contentEncoding", .value = string_value("base64")});
    return append_typed_schema(output, "string", std::move(keywords), references);
  case value_kind::literal: {
    const auto text = std::meta::extract<static_text>(
        std::meta::substitute((^^literal_text_v), {type}));
    keywords.push_back({.key = "const", .value = owned_text({text.data, text.size})});
    return append_typed_schema(output, words_of(alternative_kind_of(type)).name,
                               std::move(keywords), references);
  }
  case value_kind::json:
    return append_schema_object(output, std::move(keywords));
  case value_kind::json_object:
    return append_typed_schema(output, "object", std::move(keywords), references);
  case value_kind::json_array:
    return append_typed_schema(output, "array", std::move(keywords), references);
  case value_kind::enumeration:
    return append_enum_schema(output, type, std::move(keywords), references,
                              in_sequence_items);
  default:
    throw std::meta::exception(u8"schema generation reached a type "
                               u8"outside SupportedValue",
                               type);
  }
}

// `member` keywords sit outside optional "anyOf"; `value` keywords sit inside.
// `in_sequence_items` tracks direct sequence elements for titled enum "anyOf".
consteval void append_schema(std::vector<char>& output, const std::meta::info reflected,
                             const schema_keywords& member,
                             const schema_keywords& value,
                             schema_references& references,
                             const bool in_sequence_items) {
  const auto type = plain_type(reflected);
  const auto kind = kind_of(type);
  auto keywords = member;
  keywords.append_range(value);
  switch (kind) {
  case value_kind::optional:
    return append_optional_schema(output, type, member, value, references);
  case value_kind::adapted:
    return append_schema(output, adapter_of(type).wire, member, value, references,
                         in_sequence_items);
  case value_kind::indirect:
    return append_schema(output, element_of(type), member, value, references,
                         in_sequence_items);
  case value_kind::sequence:
    return append_sequence_schema(output, type, std::move(keywords), references);
  case value_kind::tuple:
    return append_tuple_schema(output, type, std::move(keywords), references);
  case value_kind::map:
    return append_map_schema(output, type, std::move(keywords), references);
  case value_kind::variant:
    return append_variant_schema(output, type, std::move(keywords), references);
  case value_kind::transparent:
    return append_transparent_schema(output, type, member, value, references,
                                     in_sequence_items);
  case value_kind::aggregate:
    return append_node(output, {.type = type, .tagged = false}, std::move(keywords),
                       references);
  default:
    return append_leaf_schema(output, type, kind, std::move(keywords), references,
                              in_sequence_items);
  }
}

consteval void append_definitions(std::vector<char>& output,
                                  schema_references& references) {
  output.push_back('{');
  bool first = true;
  for (const auto& definition : references.definitions) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, definition.name);
    output.push_back(':');
    append_object_schema(output, definition.node, {}, references, definition.shared);
    first = false;
  }
  output.push_back('}');
}

consteval std::string_view static_schema(const std::vector<char>& text) {
  return {std::define_static_string(text), text.size()};
}

consteval schema_references
references_of(const std::meta::info type,
              const SchemaMode mode = SchemaMode::standard) {
  // A strict schema is not recursive, and OpenAI accepts nothing beside a "$ref", so
  // it writes every object where it is used.
  if (mode == SchemaMode::strict) {
    return {.strict = true};
  }
  schema_references references{.root = root_node(type)};
  schema_graph graph{mode == SchemaMode::compact};
  graph.add(type);
  auto& definitions = references.definitions;
  std::size_t next = 0;
  for (const auto& entry : graph.nodes) {
    if (entry.node == references.root) {
      continue;
    }
    if (entry.recursive) {
      definitions.push_back(
          {.node = entry.node, .name = definition_name(entry.node).value()});
    } else if (graph.compact && entry.uses > 1) {
      // Decimal names cannot collide with recursive C++ names. Even an empty
      // object saves 76 bytes on its second use. Two refs and a new $defs cost
      // at most 52 + 3 * digits, including separators.
      auto name = decimal(next++);
      if (name.size() <= 7) {
        definitions.push_back(
            {.node = entry.node, .name = std::move(name), .shared = true});
      }
    }
  }
  std::sort(definitions.begin(), definitions.end(),
            [](const auto& left, const auto& right) { return left.name < right.name; });
  return references;
}

consteval std::string_view make_schema(const std::meta::info type,
                                       const SchemaMode mode) {
  auto references = references_of(type, mode);
  schema_keywords keywords{};
  if (!references.definitions.empty()) {
    keywords.push_back(written_keyword("$defs", [&](std::vector<char>& definitions) {
      append_definitions(definitions, references);
    }));
  }
  std::vector<char> output{};
  if (references.root.has_value()) {
    append_object_schema(output, *references.root, std::move(keywords), references);
  } else {
    append_schema(output, type, keywords, {}, references);
  }
  return static_schema(output);
}

template <typename Type, SchemaMode Mode>
consteval std::string_view schema_mode_diagnostic() {
  if constexpr (Mode == SchemaMode::strict) {
    return strict_schema_diagnostic<Type>();
  } else {
    return {};
  }
}

template <typename Type, SchemaMode Mode> consteval std::string_view schema_in_mode() {
  constexpr std::string_view problem = schema_mode_diagnostic<Type, Mode>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return make_schema(^^Type, Mode);
  } else {
    return {};
  }
}

template <typename Value, SchemaMode Mode> consteval std::string_view checked_schema() {
  constexpr std::string_view problem = supported_diagnostic<Value>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return schema_in_mode<Value, Mode>();
  } else {
    return {};
  }
}

template <typename Args, SchemaMode Mode>
consteval std::string_view checked_input_schema() {
  constexpr std::string_view problem = tool_arguments_diagnostic<Args>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return schema_in_mode<Args, Mode>();
  } else {
    return {};
  }
}

template <typename Type> consteval auto object_fields() {
  constexpr std::string_view problem = keys_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<FieldDescriptor, 0>{};
  } else {
    constexpr auto layouts = field_layouts_v<Type>;
    const bool has_schema = value_problem_v<Type, value_family::supported>.empty();
    auto references = has_schema ? references_of(^^Type) : schema_references{};
    std::array<FieldDescriptor, layouts.size()> fields{};
    for (std::size_t index = 0; index < layouts.size(); ++index) {
      const field_layout& layout = layouts[index];
      std::vector<char> schema{};
      if (has_schema) {
        append_field_schema(schema, layout, references);
      }
      fields[index] = FieldDescriptor{
          .key = layout.key_view(),
          .description =
              annotated_text(layout.member, ^^description).value_or(std::string_view{}),
          .required = layout.required,
          .schema = has_schema ? static_schema(schema) : std::string_view{},
      };
    }
    return fields;
  }
}

} // namespace schemacpp::detail
