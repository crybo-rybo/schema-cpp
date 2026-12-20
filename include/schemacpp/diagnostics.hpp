#pragma once

#if !defined(__cpp_impl_reflection)
#error "schemacpp requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <meta>
#include <schemacpp/codec.hpp>
#include <schemacpp/detail/defaults.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/detail/tools.hpp>
#include <schemacpp/tools.hpp>
#include <string_view>

/// Compile-time diagnostic text for schemacpp's concept checks (empty on success,
/// static storage duration; wording is not stable API).
namespace schemacpp {

/// Diagnostic reason why Type does not satisfy SupportedValue, or empty.
template <typename Type>
[[nodiscard]] consteval std::string_view supported_value_diagnostic() {
  return detail::supported_diagnostic<Type>();
}

/// First known default that violates a built-in constraint. Unknown initializers
/// and user validators are skipped. An empty diagnostic does not prove validity.
template <typename Type> [[nodiscard]] consteval std::string_view default_diagnostic() {
  if constexpr (constexpr auto problem = supported_value_diagnostic<Type>();
                !problem.empty()) {
    return problem;
  } else {
    if (const auto issue = detail::root_default_problem<Type>(); !issue.empty()) {
      return issue;
    }
    template for (constexpr auto owner : detail::default_owners(^^Type)) {
      if (const auto issue = detail::object_default_problem<typename[:owner:]>();
          !issue.empty()) {
        return issue;
      }
    }
    return {};
  }
}

/// Diagnostic reason why Type does not satisfy Encodable, or empty.
template <typename Type>
[[nodiscard]] consteval std::string_view encodable_diagnostic() {
  return detail::encodable_diagnostic<Type>();
}

/// Diagnostic reason why Type does not satisfy Decodable, or empty.
template <typename Type>
[[nodiscard]] consteval std::string_view decodable_diagnostic() {
  return detail::decodable_diagnostic<Type>();
}

namespace detail {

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

} // namespace detail

/// Diagnostic reason why patch_t<Type> is ill-formed, or empty.
template <typename Type> [[nodiscard]] consteval std::string_view patch_diagnostic() {
  if constexpr (constexpr auto target = detail::patch_target_problem(^^Type);
                !target.empty()) {
    return target;
  } else if constexpr (constexpr auto supported = detail::supported_diagnostic<Type>();
                       !supported.empty()) {
    return supported;
  } else {
    return detail::flattened_patch_problem(^^Type);
  }
}

/// Diagnostic reason why Type does not satisfy ToolArguments, or empty.
template <typename Type>
[[nodiscard]] consteval std::string_view tool_arguments_diagnostic() {
  return detail::tool_arguments_diagnostic<Type>();
}

/// Diagnostic reason why Args/Handler does not satisfy ToolHandlerFor, or empty.
template <typename Handler, typename Args, typename Context = void>
[[nodiscard]] consteval std::string_view tool_handler_diagnostic() {
  return detail::tool_handler_diagnostic<Handler, Args, Context>();
}

/// Diagnostic reason why Type does not satisfy Toolbox<Type, Context>, or empty.
template <typename Type, typename Context = void>
[[nodiscard]] consteval std::string_view toolbox_diagnostic() {
  return detail::toolbox_diagnostic<Type, Context>();
}

/// Diagnostic reason why bind<Entity, Context>() fails, prefixed with `api`, or empty.
template <std::meta::info Entity, typename Context = void>
[[nodiscard]] consteval std::string_view
tools_diagnostic(const std::string_view api = "schemacpp::bind") {
  return detail::entity_tools_diagnostic<Entity, Context>(api);
}

/// Diagnostic reason why arguments_t/apply() cannot bind Function, prefixed with `api`,
/// or empty.
template <std::meta::info Function, typename Context = void>
[[nodiscard]] consteval std::string_view
arguments_diagnostic(const std::string_view api = "schemacpp::apply") {
  return detail::function_arguments_diagnostic<Function, Context>(api);
}

/// Diagnostic reason why Function cannot be called on Object (void for none), prefixed
/// with `api`, or empty.
template <std::meta::info Function, typename Object = void>
[[nodiscard]] consteval std::string_view
member_call_diagnostic(const std::string_view api = "schemacpp::apply") {
  return detail::member_call_diagnostic<Function, Object>(api);
}

} // namespace schemacpp
