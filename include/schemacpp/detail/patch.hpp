#pragma once

#include <concepts>
#include <meta>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/detail/validate.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace schemacpp::detail {

template <typename Model> using patch_type = typename synthesized_patch<Model>::type;

consteval std::meta::info patch_member(const std::meta::info member) {
  std::meta::data_member_options options{};
  options.name = owned_text(std::meta::identifier_of(member));
  options.annotations.push_back(std::meta::reflect_constant(patch_member_t{member}));
  for (const auto annotation : std::meta::annotations_of(member)) {
    if (!annotation_matches(annotation, ^^default_on_error_t) &&
        !annotation_matches(annotation, ^^skip_null_t) &&
        !annotation_matches(annotation, ^^emit_null_t)) {
      options.annotations.push_back(std::meta::constant_of(annotation));
    }
  }
  const auto wrapper = is_flattened(member) ? (^^patch_type) : (^^std::optional);
  return std::meta::data_member_spec(
      std::meta::substitute(wrapper, {std::meta::type_of(member)}), options);
}

template <typename Model> struct synthesized_patch {
  static constexpr auto problem = [] consteval -> std::string_view {
    if constexpr (is_qualified(^^Model) || kind_of(^^Model) != value_kind::aggregate) {
      return static_string(
          "schemacpp::patch_t requires an unqualified plain aggregate, got " +
          display(^^Model));
    } else if constexpr (patch_model_of(^^Model) != std::meta::info{}) {
      return "schemacpp::patch_t cannot update another patch";
    } else {
      for (const auto member : data_members_of(^^Model)) {
        if (is_defaulted_argument(member)) {
          return "schemacpp::patch_t cannot update defaulted function arguments "
                 "independently";
        }
      }
    }
    return supported_diagnostic<Model>();
  }();
  static_assert(problem.empty(), problem);
  struct type;

  consteval {
    std::vector<std::meta::info> members{};
    if constexpr (problem.empty()) {
      for (const auto member : data_members_of(^^Model)) {
        members.push_back(patch_member(member));
      }
    }
    std::meta::define_aggregate(^^type, members);
  }
};

template <typename Value>
constexpr bool same_patch_value(const Value& before, const Value& after) {
  if constexpr (is_raw_json(kind_of(^^Value))) {
    return before.text == after.text;
  } else if constexpr (std::equality_comparable<Value>) {
    return before == after;
  } else if constexpr (kind_of(^^Value) == value_kind::optional) {
    return before.has_value() == after.has_value() &&
           (!before || same_patch_value(*before, *after));
  } else {
    static_assert(false,
                  "schemacpp::diff requires equality-comparable replacement values");
  }
}

template <typename Model>
constexpr void copy_differences(const Model& before, const Model& after,
                                patch_type<Model>& changes) {
  template for (constexpr std::meta::info member :
                declared_members_v<patch_type<Model>>) {
    constexpr auto original = patch_source(member);
    const auto& previous = before.[:original:];
    const auto& next = after.[:original:];
    using Value = std::remove_cvref_t<decltype(next)>;
    auto& field = changes.[:member:];
    if constexpr (is_flattened(member)) {
      detail::copy_differences(previous, next, field);
    } else if constexpr (!std::is_copy_constructible_v<Value>) {
      static_assert(false,
                    "schemacpp::diff requires copy-constructible replacement values");
    } else if (!detail::same_patch_value(previous, next)) {
      field.emplace(next);
    }
  }
}

template <typename Model, typename Patch>
constexpr void replace_members(Model& candidate, Patch&& changes) {
  using Plain = std::remove_cvref_t<Patch>;
  template for (constexpr std::meta::info member : declared_members_v<Plain>) {
    constexpr auto original = patch_source(member);
    auto& change = changes.[:member:];
    if constexpr (is_flattened(member)) {
      detail::replace_members(candidate.[:original:], std::forward_like<Patch>(change));
    } else if (change) {
      candidate.[:original:] = std::forward_like<Patch>(*change);
    }
  }
}

template <typename Model, typename Patch>
[[nodiscard]] constexpr Status apply_changes(Model& value, Patch&& changes) {
  if constexpr (has_checks_v<Model>) {
    // An adapter's conversion can reject a value, so an adapted field makes a
    // model checked even when it declares no constraints.
    static_assert(std::is_copy_constructible_v<Model>,
                  "schemacpp::apply_patch checks a copy of the model before "
                  "committing it, so applying a patch to a model with checks, "
                  "including any adapted field, requires copy construction");
    if constexpr (std::is_copy_constructible_v<Model>) {
      Model candidate = value;
      detail::replace_members(candidate, std::forward<Patch>(changes));
      if (auto status = detail::validate_root(candidate); !status) {
        return status;
      }
      value = std::move(candidate);
    }
  } else {
    detail::replace_members(value, std::forward<Patch>(changes));
  }
  return {};
}

} // namespace schemacpp::detail
