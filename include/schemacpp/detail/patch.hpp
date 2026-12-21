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
#include <string>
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

consteval std::string_view patch_target_problem(const std::meta::info type) {
  if (is_qualified(type) || kind_of(type) != value_kind::aggregate) {
    return static_string(
        "schemacpp::patch_t requires an unqualified plain aggregate, got " +
        display(type));
  }
  if (patch_model_of(type) != std::meta::info{}) {
    return "schemacpp::patch_t cannot update another patch";
  }
  for (const auto member : data_members_of(type)) {
    if (is_defaulted_argument(member)) {
      return "schemacpp::patch_t cannot update defaulted function arguments "
             "independently";
    }
  }
  return {};
}

consteval std::string_view flattened_patch_problem(const std::meta::info type) {
  for (const auto member : data_members_of(type)) {
    if (!is_flattened(member)) {
      continue;
    }
    const auto member_type = std::meta::type_of(member);
    if (const auto problem = patch_target_problem(member_type); !problem.empty()) {
      return problem;
    }
    if (const auto nested = flattened_patch_problem(member_type); !nested.empty()) {
      return nested;
    }
  }
  return {};
}

template <typename Type> consteval std::string_view patch_problem() {
  if constexpr (constexpr auto target = patch_target_problem(^^Type); !target.empty()) {
    return target;
  } else if constexpr (constexpr auto supported = supported_diagnostic<Type>();
                       !supported.empty()) {
    return supported;
  } else {
    return flattened_patch_problem(^^Type);
  }
}

template <typename Model> struct synthesized_patch {
  static constexpr auto problem = patch_problem<Model>();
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

// A noexcept swap can still require equal allocators. Restrict rollback
// to known storage types, including through optional and flattened fields.
template <typename T> consteval bool safe_patch_storage() {
  if constexpr (is_specialization_of(^^T, ^^std::optional)) {
    return safe_patch_storage<typename T::value_type>();
  } else if constexpr (is_specialization_of(^^T, ^^std::vector)) {
    return std::same_as<T, std::vector<typename T::value_type>> && !has_checks_v<T>;
  } else {
    return std::is_arithmetic_v<T> || std::is_enum_v<T> ||
           std::same_as<T, std::string> || is_raw_json(kind_of(^^T));
  }
}

// A validator can update mutable state even through a const reference.
// Validate a separate candidate whenever user code can observe the edit.
template <typename Model> consteval bool can_rollback_patch() {
  if (!validators_of(^^Model).empty() || !member_validators_of(^^Model).empty() ||
      has_extra_v<Model>) {
    return false;
  }
  template for (constexpr std::meta::info member : declared_members_v<Model>) {
    using Value = typename[:plain_type(std::meta::type_of(member)):];
    if (!validators_of(member).empty()) {
      return false;
    }
    if constexpr (is_flattened(member)) {
      if (!can_rollback_patch<Value>()) {
        return false;
      }
    } else if constexpr (!safe_patch_storage<Value>() ||
                         !std::is_nothrow_swappable_v<Value>) {
      return false;
    }
  }
  return true;
}

template <typename Model>
constexpr void swap_members(Model& value, patch_type<Model>& changes) noexcept {
  template for (constexpr std::meta::info member :
                declared_members_v<patch_type<Model>>) {
    constexpr auto original = patch_source(member);
    auto& change = changes.[:member:];
    if constexpr (is_flattened(member)) {
      detail::swap_members(value.[:original:], change);
    } else if (change) {
      using std::swap;
      swap(value.[:original:], *change);
    }
  }
}

template <typename Patch>
constexpr void stage_members(const Patch& changes, Patch& staged) {
  template for (constexpr std::meta::info member : declared_members_v<Patch>) {
    const auto& change = changes.[:member:];
    auto& slot = staged.[:member:];
    if constexpr (is_flattened(member)) {
      detail::stage_members(change, slot);
    } else if (change) {
      slot.emplace(*change);
    }
  }
}

template <typename Model>
[[nodiscard]] constexpr Status swap_and_validate(Model& value,
                                                 patch_type<Model>& changes) {
  struct rollback_guard {
    Model& target;
    patch_type<Model>& backup;
    bool committed{};

    constexpr ~rollback_guard() noexcept {
      if (!committed) {
        detail::swap_members(target, backup);
      }
    }
  };
  detail::swap_members(value, changes);
  rollback_guard guard{.target = value, .backup = changes};
  if (auto status = detail::validate_root(value); !status) {
    return status;
  }
  guard.committed = true;
  return {};
}

template <typename Model, typename Patch>
[[nodiscard]] constexpr Status apply_changes(Model& value, Patch&& changes) {
  if constexpr (has_checks_v<Model>) {
    // An adapter's conversion can reject a value, so an adapted field makes a
    // model checked even when it declares no constraints.
    static_assert(std::is_copy_constructible_v<Model>,
                  "schemacpp::apply_patch requires a copy-constructible model "
                  "for checked updates, including models with adapted fields");
    if constexpr (std::is_copy_constructible_v<Model>) {
      if constexpr (can_rollback_patch<Model>()) {
        if constexpr (std::is_rvalue_reference_v<Patch&&>) {
          return detail::swap_and_validate(value, changes);
        } else {
          patch_type<Model> staged{};
          detail::stage_members(changes, staged);
          return detail::swap_and_validate(value, staged);
        }
      } else {
        Model candidate = value;
        detail::replace_members(candidate, std::forward<Patch>(changes));
        if (auto status = detail::validate_root(candidate); !status) {
          return status;
        }
        value = std::move(candidate);
      }
    }
  } else {
    detail::replace_members(value, std::forward<Patch>(changes));
  }
  return {};
}

} // namespace schemacpp::detail
