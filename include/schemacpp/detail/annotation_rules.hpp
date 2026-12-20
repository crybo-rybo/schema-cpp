#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <meta>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/model.hpp>
#include <string>
#include <vector>

namespace schemacpp::detail {

// Matches schemacpp (and inline schemacpp::annotations) membership so new
// annotations are checked automatically.
consteval bool is_own_annotation_type(const std::meta::info type) {
  if (!std::meta::has_parent(type)) {
    return false;
  }
  const auto parent = std::meta::parent_of(type);
  return parent == (^^::schemacpp) || parent == (^^::schemacpp::annotations);
}

consteval std::string own_annotation_name(const std::meta::info annotation) {
  const auto type = plain_type(std::meta::type_of(annotation));
  if (!is_own_annotation_type(type)) {
    return {};
  }
  return "schemacpp::" +
         owned_text(std::meta::identifier_of(std::meta::has_template_arguments(type)
                                                 ? std::meta::template_of(type)
                                                 : type));
}

// The spelling a user writes: `schemacpp::skip` for a `skip_t` annotation.
consteval std::string public_annotation_name(const std::meta::info annotation) {
  auto name = own_annotation_name(annotation);
  if (name.ends_with("_t")) {
    name.resize(name.size() - 2);
  }
  return name;
}

enum annotation_target : unsigned {
  on_member = 1,
  on_parameter = 2,
  on_object = 4,
  on_wrapper = 8,
  on_enum = 16,
  on_enumerator = 32,
  on_tool = 64,
  on_validator = 128,
};

struct annotation_rule {
  std::meta::info what;
  unsigned targets;
};

inline constexpr auto field_targets = on_member | on_parameter;
inline constexpr auto class_targets = on_object | on_wrapper;
inline constexpr auto schema_targets = field_targets | class_targets | on_enum;

// List each annotation type or class template once. An unlisted schemacpp
// annotation has no valid target. Other libraries' annotations pass through.
inline constexpr annotation_rule annotation_rules[]{
    {^^name, field_targets | on_enumerator | on_tool},
    {^^alias, field_targets},
    {^^description, schema_targets},
    {^^title, schema_targets | on_enumerator | on_tool},
    {^^format, schema_targets},
    {^^deprecated_t, schema_targets | on_tool},
    {^^keyword, schema_targets},
    {^^keyword_string, schema_targets},
    {^^rename_all, on_object | on_enum},
    {^^tag, on_object},
    {^^tag_key, on_object},
    {^^default_tag_t, on_object},
    {^^ignore_unknown_t, on_object},
    {^^skip_t, on_member},
    {^^extra_t, on_member},
    {^^skip_null_t, field_targets | on_object},
    {^^default_on_error_t, field_targets | on_object},
    {^^emit_null_t, on_member},
    {^^flatten_t, on_member},
    {^^transparent_t, on_wrapper},
    {^^range, field_targets},
    {^^multiple_of, field_targets},
    {^^length, field_targets},
    {^^items, field_targets},
    {^^properties, field_targets},
    {^^pattern, field_targets},
    {^^normalize_t, field_targets | class_targets},
    {^^check_t, field_targets | class_targets},
    {^^tool, on_tool},
    {^^validator_t, on_validator},
};

static_assert(std::size(annotation_rules) < 64);

consteval std::size_t annotation_index(const std::meta::info what) {
  for (std::size_t i = 0; i < std::size(annotation_rules); ++i) {
    if (annotation_rules[i].what == what) {
      return i;
    }
  }
  return std::size(annotation_rules);
}

template <std::meta::info What>
inline constexpr auto annotation_bit_v = std::uint64_t{1} << annotation_index(What);

// The checker reads the reflection list once. Preserve declaration order for
// payload validation, including check functions and custom schema keywords.
struct annotation_set {
  std::meta::info entity;
  std::vector<std::meta::info> values;
  std::meta::info misplaced{};

  consteval annotation_set(const std::meta::info subject,
                           const annotation_target target)
      : entity{subject}, values{std::meta::annotations_of(subject)} {
    for (const auto annotation : values) {
      const auto type = plain_type(std::meta::type_of(annotation));
      if (!is_own_annotation_type(type)) {
        continue;
      }
      const auto what =
          std::meta::has_template_arguments(type) ? std::meta::template_of(type) : type;
      const auto i = annotation_index(what);
      if (misplaced == std::meta::info{} &&
          (i == std::size(annotation_rules) ||
           (annotation_rules[i].targets & target) == 0)) {
        misplaced = annotation;
      }
      const auto bit = std::uint64_t{1} << i;
      repeated |= present & bit;
      present |= bit;
    }
  }

  template <std::meta::info What> consteval bool has() const {
    return (present & annotation_bit_v<What>) != 0;
  }

  template <std::meta::info What> consteval bool duplicate() const {
    return (repeated & annotation_bit_v<What>) != 0;
  }

  consteval bool duplicate(const std::meta::info what) const {
    return repeated && (repeated & (std::uint64_t{1} << annotation_index(what))) != 0;
  }

  consteval bool has_class_annotation() const {
    return has<^^tag>() || has<^^tag_key>() || has<^^default_tag_t>() ||
           has<^^ignore_unknown_t>();
  }

private:
  std::uint64_t present{};
  std::uint64_t repeated{};
};

} // namespace schemacpp::detail
