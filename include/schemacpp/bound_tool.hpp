#pragma once

#if !defined(__cpp_impl_reflection)
#error "schemacpp requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <concepts>
#include <cstddef>
#include <functional>
#include <optional>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace schemacpp::detail {

// Typed bindings borrow nodes synchronously. Custom view handlers may retain a
// JsonView, so their text calls always build a shared, owning document.
template <typename... Leading> class tool_handler {
  using node_fn_ptr = Result<Json> (*)(Leading..., json_node);
  using node_function =
      std::move_only_function<Result<Json>(Leading..., json_node) const>;
  using view_function =
      std::move_only_function<Result<Json>(Leading..., const JsonView&) const>;
  using text_function = std::move_only_function<Result<Json>(Leading..., Json) const>;

public:
  tool_handler() noexcept = default;
  tool_handler(std::nullptr_t) noexcept {}
  tool_handler(const tool_handler&) = delete;
  tool_handler& operator=(const tool_handler&) = delete;
  tool_handler(tool_handler&& other) noexcept
      : function_{std::exchange(other.function_, std::monostate{})} {}
  tool_handler& operator=(tool_handler&& other) noexcept {
    if (this != &other) {
      function_ = std::exchange(other.function_, std::monostate{});
    }
    return *this;
  }

  tool_handler(std::in_place_type_t<json_node>, const node_fn_ptr handler) noexcept
      : function_{std::in_place_type<node_fn_ptr>, handler} {}

  template <typename Handler>
    requires(!std::same_as<std::remove_cvref_t<Handler>, node_fn_ptr>)
  tool_handler(std::in_place_type_t<json_node>, Handler&& handler)
      : function_{std::in_place_type<node_function>, std::forward<Handler>(handler)} {}

  // Excludes tool_handler itself so copy attempts hit the deleted copy constructor.
  template <typename Handler>
    requires(!std::same_as<std::remove_cvref_t<Handler>, tool_handler> &&
             std::constructible_from<view_function, Handler>)
  tool_handler(Handler&& handler)
      : function_{std::in_place_type<view_function>, std::forward<Handler>(handler)} {}

  template <typename Handler>
    requires(!std::same_as<std::remove_cvref_t<Handler>, tool_handler> &&
             !std::constructible_from<view_function, Handler> &&
             std::constructible_from<text_function, Handler>)
  tool_handler(Handler&& handler)
      : function_{std::in_place_type<text_function>, std::forward<Handler>(handler)} {}

  [[nodiscard]] explicit operator bool() const noexcept {
    return std::visit(
        [](const auto& handler) {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(handler)>,
                                     std::monostate>) {
            return false;
          } else {
            return static_cast<bool>(handler);
          }
        },
        function_);
  }

  [[nodiscard]] friend bool operator==(const tool_handler& handler,
                                       std::nullptr_t) noexcept {
    return !handler;
  }

  [[nodiscard]] Result<Json> operator()(Leading... leading,
                                        const JsonView& arguments) const {
    if (const auto* fast = std::get_if<node_fn_ptr>(&function_)) [[likely]] {
      return (*fast)(leading..., json_node{arguments});
    }
    if (const auto* typed = std::get_if<node_function>(&function_)) {
      return (*typed)(leading..., json_node{arguments});
    }
    if (const auto* view = std::get_if<view_function>(&function_)) {
      return (*view)(leading..., arguments);
    }
    return std::get<text_function>(function_)(
        leading..., Json{.text = std::string{arguments.source()}});
  }

  // Templated on Ref so braced `{"..."}` selects the Json overload unambiguously.
  template <std::same_as<JsonRef> Ref>
  [[nodiscard]] Result<Json> operator()(Leading... leading, const Ref arguments) const {
    if (const auto* fast = std::get_if<node_fn_ptr>(&function_)) [[likely]] {
      return (*fast)(leading..., json_node{arguments});
    }
    if (const auto* typed = std::get_if<node_function>(&function_)) {
      return (*typed)(leading..., json_node{arguments});
    }
    if (const auto* view = std::get_if<view_function>(&function_)) {
      const auto parsed = json_node::parse(arguments.source());
      if (!parsed) [[unlikely]] {
        return argument_failure(
            invalid_json_error("tool arguments are not valid JSON", parsed.error()));
      }
      return (*view)(leading..., *parsed);
    }
    return std::get<text_function>(function_)(
        leading..., Json{.text = std::string{arguments.source()}});
  }

  // Templated on Text so braced `{"..."}` selects the Json overload unambiguously.
  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> operator()(Leading... leading,
                                        const Text& arguments) const {
    return call_text(leading..., std::string_view{arguments});
  }

  [[nodiscard]] Result<Json> operator()(Leading... leading,
                                        const Json& arguments) const {
    return call_text(leading..., std::string_view{arguments.text});
  }

  [[nodiscard]] Result<Json> operator()(Leading... leading, Json&& arguments) const {
    if (const auto* raw = std::get_if<text_function>(&function_)) [[unlikely]] {
      return (*raw)(leading..., std::move(arguments));
    }
    return call_text(leading..., std::string_view{arguments.text});
  }

private:
  template <typename Handler>
  [[nodiscard]] static Result<Json>
  call_text_on_node(const Handler& handler, Leading... leading,
                    const std::string_view arguments) {
    json_input input;
    const auto parsed = input.parse(arguments);
    if (!parsed) [[unlikely]] {
      return argument_failure(
          invalid_json_error("tool arguments are not valid JSON", parsed.error()));
    }
    return handler(leading..., *parsed);
  }

  [[nodiscard]] Result<Json> call_text(Leading... leading,
                                       const std::string_view arguments) const {
    if (const auto* fast = std::get_if<node_fn_ptr>(&function_)) [[likely]] {
      return call_text_on_node(*fast, leading..., arguments);
    }
    if (const auto* typed = std::get_if<node_function>(&function_)) {
      return call_text_on_node(*typed, leading..., arguments);
    }
    if (const auto* view = std::get_if<view_function>(&function_)) {
      const auto parsed = json_node::parse(arguments);
      if (!parsed) [[unlikely]] {
        return argument_failure(
            invalid_json_error("tool arguments are not valid JSON", parsed.error()));
      }
      return (*view)(leading..., *parsed);
    }
    return std::get<text_function>(function_)(leading...,
                                              Json{.text = std::string{arguments}});
  }

  std::variant<std::monostate, node_fn_ptr, node_function, view_function, text_function>
      function_{};
};

// Trait instead of conditional_t so `const void&` is never formed.
template <typename Context> struct tool_function {
  using type = tool_handler<const Context&>;
};

template <> struct tool_function<void> {
  using type = tool_handler<>;
};

} // namespace schemacpp::detail

/// Bound tool results, handlers, and descriptors produced by <schemacpp/tools.hpp>.
namespace schemacpp {

/// Move-only type-erased handler of one bound tool, callable when const.
template <typename Context = void>
using ToolFunction = typename detail::tool_function<Context>::type;

/// One tool ready to list and call: its contract and its handler.
template <typename Context = void> struct BoundTool {
  std::string name{};
  std::string description{};
  Json input_schema{};
  /// Generated output schema, or empty when the tool returns void or Status.
  std::optional<Json> output_schema{};
  ToolFunction<Context> invoke{};
  std::string title{};
  bool deprecated{};
};

/// One tool's contract without a handler; all views point at static storage.
struct ToolDescriptor {
  std::string_view name{};
  std::string_view description{};
  std::string_view input_schema{};
  /// Generated output schema, or empty when the tool returns void or Status.
  std::string_view output_schema{};
  std::string_view title{};
  bool deprecated{};
};

} // namespace schemacpp
