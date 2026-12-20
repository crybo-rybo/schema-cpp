#pragma once

#if !defined(__cpp_impl_reflection)
#error "Scrydantic requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <optional>
#include <scrydantic/detail/tools.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>

/// Bound tool results, handlers, and descriptors produced by <scrydantic/tools.hpp>.
namespace scrydantic {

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

} // namespace scrydantic
