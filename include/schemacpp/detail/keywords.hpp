#pragma once

#include <algorithm>
#include <array>
#include <meta>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/annotation_rules.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Schema-only annotations (title, format, deprecated, keyword, keyword_string).
namespace schemacpp::detail {

consteval std::string_view extra_keyword_name(const std::meta::info annotation) {
  if (annotation_matches(annotation, ^^title)) {
    return "schemacpp::title";
  }
  if (annotation_matches(annotation, ^^format)) {
    return "schemacpp::format";
  }
  if (annotation_matches(annotation, ^^deprecated_t)) {
    return "schemacpp::deprecated";
  }
  if (annotation_matches(annotation, ^^keyword)) {
    return "schemacpp::keyword";
  }
  if (annotation_matches(annotation, ^^keyword_string)) {
    return "schemacpp::keyword_string";
  }
  return {};
}

// Annotations emitting fixed or custom keys that participate in duplicate-key checks.
consteval bool is_keyed_extra_annotation(const std::meta::info annotation) {
  return is_custom_keyword(annotation) || annotation_matches(annotation, ^^format) ||
         annotation_matches(annotation, ^^deprecated_t);
}

template <auto Annotation>
inline constexpr static_text keyword_key_v{Annotation.key.text,
                                           sizeof(Annotation.key.text) - 1};

template <auto Annotation>
inline constexpr static_text keyword_value_v{Annotation.value.text,
                                             sizeof(Annotation.value.text) - 1};

consteval std::string_view keyword_text(const std::meta::info annotation,
                                        const std::meta::info variable) {
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute(variable, {std::meta::constant_of(annotation)}));
  return {text.data, text.size};
}

consteval std::string_view keyword_key(const std::meta::info annotation) {
  return keyword_text(annotation, ^^keyword_key_v);
}

consteval std::optional<std::string> keyword_value(const std::meta::info annotation) {
  const auto text = keyword_text(annotation, ^^keyword_value_v);
  if (annotation_matches(annotation, ^^keyword)) {
    return schemacpp::compact_json(text);
  }
  std::string value{};
  append_json_string(value, text);
  return value;
}

// Keywords emitted by schema.hpp; custom keyword annotations cannot shadow them.
inline constexpr std::array<std::string_view, 24> reserved_keywords{
    "$defs",
    "$ref",
    "additionalProperties",
    "anyOf",
    "const",
    "default",
    "description",
    "enum",
    "exclusiveMaximum",
    "exclusiveMinimum",
    "items",
    "maxItems",
    "maxLength",
    "maximum",
    "minItems",
    "minLength",
    "minimum",
    "multipleOf",
    "oneOf",
    "pattern",
    "properties",
    "required",
    "title",
    "type",
};

consteval std::string_view extra_annotation_key(const std::meta::info annotation) {
  if (annotation_matches(annotation, ^^format)) {
    return "format";
  }
  if (annotation_matches(annotation, ^^deprecated_t)) {
    return "deprecated";
  }
  return keyword_key(annotation);
}

// Earlier models use uniqueItems as a schema-only keyword on vectors,
// contentEncoding on std::string, and minProperties or maxProperties on
// classes. Reserve these keywords only where the codec supplies them itself:
// on sets, tuples, maps, base64 bytes, and propertyNames on a class with an
// extra map, which uses it to exclude input aliases.
consteval bool generated_shape_keyword(const std::meta::info entity,
                                       const std::string_view key) {
  const bool unique = key == "uniqueItems";
  const bool positions = key == "prefixItems";
  const bool count = key == "minProperties" || key == "maxProperties";
  const bool names = key == "propertyNames";
  const bool encoding = key == "contentEncoding";
  if (!unique && !positions && !count && !names && !encoding) {
    return false;
  }
  const auto declared = std::meta::is_type(entity) ? entity : value_type_of(entity);
  auto type = unwrap_transparent(declared, true);
  if (kind_of(type) == value_kind::optional) {
    type = unwrap_transparent(element_of(type), true);
  }
  if (unique) {
    return sequence_kind_of(type) == sequence_kind::set;
  }
  if (encoding) {
    return kind_of(type) == value_kind::bytes;
  }
  if (names) {
    return kind_of(type) == value_kind::aggregate &&
           extra_field_of(type).member != std::meta::info{};
  }
  return kind_of(type) == (positions ? value_kind::tuple : value_kind::map);
}

consteval std::string custom_keyword_problem(const std::meta::info entity,
                                             const std::meta::info annotation,
                                             const std::string_view key) {
  const auto shown = "the key \"" + owned_text(key) + "\"";
  if (key.empty()) {
    return "carries a keyword annotation with an empty key";
  }
  if (!keyword_value(annotation)) {
    return "carries a schemacpp::keyword with " + shown +
           " whose value is not one JSON value";
  }
  if (std::ranges::contains(reserved_keywords, key) ||
      generated_shape_keyword(entity, key)) {
    return "carries a keyword annotation with " + shown +
           ", which schemacpp writes itself; an annotation cannot replace a "
           "generated keyword";
  }
  return {};
}

consteval std::string extra_keywords_problem(const annotation_set& annotations) {
  if (annotations.duplicate<^^title>()) {
    return "has more than one schemacpp::title annotation";
  }
  std::vector<std::string_view> keys{};
  for (const auto annotation : annotations.values) {
    if (!is_keyed_extra_annotation(annotation)) {
      continue;
    }
    const auto key = extra_annotation_key(annotation);
    if (is_custom_keyword(annotation)) {
      if (auto reason = custom_keyword_problem(annotations.entity, annotation, key);
          !reason.empty()) {
        return reason;
      }
    }
    if (std::ranges::contains(keys, key)) {
      return "has more than one keyword annotation with the key \"" + owned_text(key) +
             "\"";
    }
    keys.push_back(key);
  }
  return {};
}

consteval std::vector<schema_keyword> extra_keywords(const std::meta::info entity) {
  std::vector<schema_keyword> keywords{};
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, ^^title)) {
      std::string value{};
      append_json_string(value, annotation_text(annotation));
      keywords.push_back({.key = "title", .value = std::move(value)});
    } else if (annotation_matches(annotation, ^^format)) {
      std::string value{};
      append_json_string(value, annotation_text(annotation));
      keywords.push_back({.key = "format", .value = std::move(value)});
    } else if (annotation_matches(annotation, ^^deprecated_t)) {
      keywords.push_back({.key = "deprecated", .value = "true"});
    } else if (is_custom_keyword(annotation)) {
      keywords.push_back({.key = owned_text(keyword_key(annotation)),
                          .value = keyword_value(annotation).value()});
    }
  }
  return keywords;
}

} // namespace schemacpp::detail
