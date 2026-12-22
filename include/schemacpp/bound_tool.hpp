#pragma once

#if !defined(__cpp_impl_reflection)
#error "schemacpp requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <optional>
#include <schemacpp/detail/tools.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>

/// Bound tool results, handlers, and descriptors produced by <schemacpp/tools.hpp>.
namespace schemacpp {

/// Move-only type-erased handler of one bound tool, callable when const.
template <typename Context = void>
using ToolFunction = typename detail::tool_function<Context>::type;

/// One tool ready to list and call: its contract and its handler.
template <typename Context = void> struct BoundTool {
  std::string name{};
  std::string description{};
  /// Generated input schema, with its properties in declaration order.
  Json input_schema{};
  /// Generated output schema, or empty when the tool returns void or Status.
  std::optional<Json> output_schema{};
  ToolFunction<Context> invoke{};
  /// Empty when the function has no schemacpp::title.
  std::optional<std::string> title{};
  bool deprecated{};
  /// The kind of every result: the `type` of the output schema, with `number` for
  /// integers as well. Empty when there is no such schema or it has no single type.
  std::optional<JsonKind> output_kind{};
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
  /// As BoundTool::output_kind.
  std::optional<JsonKind> output_kind{};
};

} // namespace schemacpp
