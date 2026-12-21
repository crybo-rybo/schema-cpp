#pragma once

#if !defined(__cpp_impl_reflection)
#error "schemacpp requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <memory>
#include <meta>
#include <optional>
#include <ranges>
#include <schemacpp/annotations.hpp>
#include <schemacpp/bound_tool.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/decode_options.hpp>
#include <schemacpp/detail/binding.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/tools.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

/// Reflected tool discovery, binding, descriptors, and invocation
/// (<schemacpp/bound_tool.hpp> declares BoundTool, ToolFunction, ToolDescriptor).
namespace schemacpp {

/// Specialize to supply `Parameter` from `const Context&` rather than JSON arguments.
template <typename Parameter, typename Context> struct supplier;

/// Callables invocable when const with Args (optionally preceded by `const Context&`).
template <typename Handler, typename Args, typename Context = void>
concept ToolHandlerFor = ToolArguments<Args> &&
                         detail::tool_handler_problem<Handler, Args, Context>().empty();

/// Complete classes with at least one valid public `[[= schemacpp::tool{...}]]` member
/// function (`const` when `Type` is const).
template <typename Type, typename Context = void>
concept Toolbox = detail::toolbox_problem(^^Type, ^^Context).empty();

/// Returns reflections of functions in `scope` carrying `annotation`, in declaration
/// order (skips templates and namespace aliases).
consteval std::vector<std::meta::info>
annotated_functions_of(const std::meta::info scope, const std::meta::info annotation) {
  return detail::annotated_functions_of(scope, std::meta::is_type(annotation)
                                                   ? std::meta::dealias(annotation)
                                                   : annotation);
}

/// Captures TU-local declarations of `function` at the call site for
/// arguments_t/apply(); wrappers must compute and forward this default.
consteval std::meta::info binding_of(const std::meta::info function,
                                     const std::meta::info context) {
  const auto reason = detail::function_problem(function, context);
  if (reason.empty()) {
    return detail::bound_function_of(function, context);
  }
  return std::meta::substitute(^^detail::unbound_function,
                               {
                                   detail::constant_text(detail::call_diagnostic(
                                       "schemacpp::apply", function, reason))});
}

/// Reflected argument aggregate for `Function` (defaulted `Binding` captures TU-local
/// declarations at the call site).
template <std::meta::info Function, typename Context = void,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
using arguments_t = detail::function_arguments_t<Binding>;

/// Calls free or static member `Function` with decoded `arguments` (without Context).
template <std::meta::info Function, typename Context = void,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires std::is_void_v<Context>
decltype(auto) apply(arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(static_cast<void*>(nullptr),
                                                 detail::no_context{}, arguments);
}

/// Calls free or static member `Function` with `context` and `arguments` (fails to
/// compile if any supplier returns a Result; use try_apply()).
template <std::meta::info Function, typename Context,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires(!std::is_void_v<Context>)
decltype(auto) apply(const std::type_identity_t<Context>& context,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(static_cast<void*>(nullptr), context,
                                                 arguments);
}

/// Calls non-static member `Function` on `object` with `arguments` (without Context).
template <
    std::meta::info Function, typename Context = void,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires std::is_void_v<Context>
decltype(auto) apply(Object& object,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(std::addressof(object),
                                                 detail::no_context{}, arguments);
}

/// Calls non-static member `Function` on `object` with `context` and `arguments`.
template <
    std::meta::info Function, typename Context,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires(!std::is_void_v<Context>)
decltype(auto) apply(Object& object, const std::type_identity_t<Context>& context,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(std::addressof(object), context,
                                                 arguments);
}

/// Calls free or static member `Function` with `arguments`, returning a Result so
/// generic wrappers can treat contextual and non-contextual functions uniformly.
template <std::meta::info Function, typename Context = void,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires std::is_void_v<Context>
[[nodiscard]] auto try_apply(arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(static_cast<void*>(nullptr),
                                                     detail::no_context{}, arguments);
}

/// Calls `Function` with `context` and `arguments`, returning a Result so any refusing
/// supplier short-circuits with its Error.
template <std::meta::info Function, typename Context,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires(!std::is_void_v<Context>)
[[nodiscard]] auto try_apply(const std::type_identity_t<Context>& context,
                             arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(static_cast<void*>(nullptr),
                                                     context, arguments);
}

/// Calls non-static member `Function` on `object` with `arguments`, returning a Result
/// so generic wrappers can treat contextual and non-contextual functions uniformly.
template <
    std::meta::info Function, typename Context = void,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires std::is_void_v<Context>
[[nodiscard]] auto try_apply(Object& object,
                             arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(std::addressof(object),
                                                     detail::no_context{}, arguments);
}

/// Calls member `Function` on `object` with `context` and `arguments`, returning a
/// Result so any refusing supplier short-circuits with its Error.
template <
    std::meta::info Function, typename Context,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires(!std::is_void_v<Context>)
[[nodiscard]] auto try_apply(Object& object,
                             const std::type_identity_t<Context>& context,
                             arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(std::addressof(object), context,
                                                     arguments);
}

/// Captures TU-local `[[= schemacpp::tool{...}]]` declarations in `entity` for
/// bind()/describe(); wrappers must compute and forward this default.
consteval std::meta::info tools_of(const std::meta::info entity,
                                   const std::meta::info context) {
  if (!detail::entity_problem(entity, context).empty()) {
    return ^^detail::tool_set<>;
  }
  const bool is_ns = std::meta::is_namespace(entity);
  return detail::tool_set_of(is_ns ? annotated_functions_of(entity, ^^tool)
                                   : std::vector{entity},
                             context, is_ns);
}

/// Captures TU-local `[[= schemacpp::tool{...}]]` member declarations of toolbox
/// `type`; wrappers must compute and forward this default.
consteval std::meta::info toolbox_tools_of(const std::meta::info type,
                                           const std::meta::info context) {
  if (!detail::toolbox_problem(type, context).empty()) {
    return ^^detail::tool_set<>;
  }
  return detail::tool_set_of(annotated_functions_of(detail::plain_type(type), ^^tool),
                             context, true);
}

/// Validate and encode a completed tool return exactly as a bound handler does.
/// Pass the function's own result after checking try_apply() for supplier failure.
template <typename Return>
  requires(detail::result_type_problem(^^std::remove_cvref_t<Return>).empty())
[[nodiscard]] Result<Json> encode_tool_result(Return&& result) {
  return detail::encode_handler_result(std::forward<Return>(result));
}

/// Acknowledge a successful void call.
[[nodiscard]] inline Result<Json> encode_tool_result() {
  return detail::acknowledgment();
}

/// Wraps a const-callable `handler` taking `Args` into a type-erased ToolFunction.
template <typename Args, typename Context = void, typename Handler>
[[nodiscard]] ToolFunction<Context> bind_handler(Handler&& handler,
                                                 const DecodeOptions& options = {}) {
  constexpr auto problem = detail::tool_handler_diagnostic<Handler, Args, Context>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return detail::make_tool_handler<Args, Context>(std::forward<Handler>(handler),
                                                    options);
  } else {
    return {};
  }
}

/// Binds a callable with the input and output schemas inferred from its signature.
template <typename Args, SchemaMode Mode, typename Context = void, typename Handler>
[[nodiscard]] BoundTool<Context>
make_tool(std::string_view name, std::string_view description, Handler&& handler,
          const DecodeOptions& options = {}) {
  constexpr auto problem = detail::tool_handler_diagnostic<Handler, Args, Context>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    auto invoke = detail::make_tool_handler<Args, Context>(
        std::forward<Handler>(handler), options);
    constexpr auto result =
        detail::handler_return_type<std::decay_t<Handler>, Args, Context>();
    return detail::bind_descriptor<Context>(
        {.name = name,
         .description = description,
         .input_schema = input_schema_v<Args, Mode>,
         .output_schema = detail::output_schema_of<result, Mode>()},
        std::move(invoke));
  } else {
    return {};
  }
}

template <typename Args, typename Context = void, typename Handler>
[[nodiscard]] BoundTool<Context>
make_tool(std::string_view name, std::string_view description, Handler&& handler,
          const DecodeOptions& options = {}) {
  return make_tool<Args, SchemaMode::standard, Context>(
      name, description, std::forward<Handler>(handler), options);
}

/// Binds a `[[= schemacpp::tool{...}]]` function or namespace (defaulted `Tools`
/// captures TU-local declarations at the call site).
template <std::meta::info Entity, SchemaMode Mode, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(const DecodeOptions& options = {}) {
  if constexpr (detail::is_empty_tool_set_v<Tools>) {
    constexpr std::string_view problem =
        detail::entity_tools_diagnostic<Entity, Context>("schemacpp::bind");
    static_assert(problem.empty(), problem);
    return {};
  } else {
    return detail::bound_tools<Context, Mode>(Tools{}, std::shared_ptr<void>{},
                                              options);
  }
}

template <std::meta::info Entity, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(const DecodeOptions& options = {}) {
  return bind<Entity, SchemaMode::standard, Context, Tools>(options);
}

/// Binds every `[[= schemacpp::tool{...}]]` member function of `toolbox` (returns
/// empty if null; defaulted `Tools` captures TU-local declarations).
template <SchemaMode Mode, typename Context = void, typename Toolbox,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(std::shared_ptr<Toolbox> toolbox,
                                                   const DecodeOptions& options = {}) {
  if constexpr (detail::is_empty_tool_set_v<Tools>) {
    constexpr std::string_view problem = detail::toolbox_diagnostic<Toolbox, Context>();
    static_assert(problem.empty(), problem);
    return {};
  } else {
    if (toolbox == nullptr) {
      return {};
    }
    return detail::bound_tools<Context, Mode>(Tools{}, toolbox, options);
  }
}

template <typename Context = void, typename Toolbox,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(std::shared_ptr<Toolbox> toolbox,
                                                   const DecodeOptions& options = {}) {
  return bind<SchemaMode::standard, Context, Toolbox, Tools>(std::move(toolbox),
                                                             options);
}

/// Returns compile-time ToolDescriptors for `Entity` without handlers (defaulted
/// `Tools` captures TU-local declarations).
template <std::meta::info Entity, SchemaMode Mode, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  if constexpr (detail::is_empty_tool_set_v<Tools>) {
    constexpr std::string_view problem =
        detail::entity_tools_diagnostic<Entity, Context>("schemacpp::describe");
    static_assert(problem.empty(), problem);
  }
  return detail::tool_descriptors<Mode>(Tools{});
}

template <std::meta::info Entity, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  return describe<Entity, SchemaMode::standard, Context, Tools>();
}

/// Returns compile-time ToolDescriptors for `Toolbox` without an instance or handlers
/// (defaulted `Tools` captures TU-local declarations).
template <typename Toolbox, SchemaMode Mode, typename Context = void,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  if constexpr (detail::is_empty_tool_set_v<Tools>) {
    constexpr std::string_view problem = detail::toolbox_diagnostic<Toolbox, Context>();
    static_assert(problem.empty(), problem);
  }
  return detail::tool_descriptors<Mode>(Tools{});
}

template <typename Toolbox, typename Context = void,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  return describe<Toolbox, SchemaMode::standard, Context, Tools>();
}

namespace detail {

[[nodiscard]] inline std::uint32_t
tool_name_hash(const std::string_view name) noexcept {
  constexpr std::uint64_t k1 = 0x9e3779b185ebca87ULL;
  constexpr std::uint64_t k2 = 0xc2b2ae3d27d4eb4fULL;
  const char* data = name.data();
  std::size_t size = name.size();
  std::uint64_t hash = size * k1;
  while (size >= 8U) {
    std::uint64_t word = 0;
    std::memcpy(&word, data, 8U);
    hash = (hash ^ (word * k2)) * k1;
    data += 8U;
    size -= 8U;
  }
  if (size != 0U) {
    std::uint64_t tail = 0;
    std::memcpy(&tail, data, size);
    hash = (hash ^ (tail * k2)) * k1;
  }
  hash ^= hash >> 33U;
  hash *= 0xff51afd7ed558ccdULL;
  hash ^= hash >> 33U;
  return static_cast<std::uint32_t>(hash);
}

} // namespace detail

/// Move-only registry of uniquely named BoundTools with O(1) lookup and dispatch.
template <typename Context = void> class ToolSet {
  template <typename Group>
  static constexpr bool is_group = std::same_as<Group, BoundTool<Context>> ||
                                   std::same_as<Group, std::vector<BoundTool<Context>>>;

  static constexpr std::uint32_t empty_slot = ~std::uint32_t{0};

  struct name_slot {
    std::uint32_t hash{};
    std::uint32_t index{empty_slot};
  };

public:
  ToolSet() = default;
  /// Deleted so std::is_copy_constructible stays false (vector of move-only
  /// handlers alone does not disable it).
  ToolSet(const ToolSet&) = delete;
  ToolSet& operator=(const ToolSet&) = delete;
  ToolSet(ToolSet&&) noexcept = default;
  ToolSet& operator=(ToolSet&&) noexcept = default;

  /// Builds a ToolSet, failing if any tool lacks a handler or two share a name.
  [[nodiscard]] static Result<ToolSet> make(std::vector<BoundTool<Context>> tools) {
    ToolSet set{};
    set.tools_ = std::move(tools);
    const auto unhandled = std::ranges::find_if(
        set.tools_, [](const BoundTool<Context>& tool) { return !tool.invoke; });
    if (unhandled != set.tools_.end()) {
      return std::unexpected(detail::missing_handler_error(unhandled->name));
    }
    if (const auto duplicate = set.build_index()) {
      return std::unexpected(detail::duplicate_tool_error(*duplicate));
    }
    return set;
  }

  /// Combine individual tools and groups in order, checking across all names.
  template <typename... Groups>
    requires(sizeof...(Groups) > 0 && (is_group<Groups> && ...))
  [[nodiscard]] static Result<ToolSet> make(std::vector<BoundTool<Context>> first,
                                            Groups... rest) {
    const auto as_span =
        []<typename Group>(Group& group) -> std::span<BoundTool<Context>> {
      if constexpr (std::same_as<Group, BoundTool<Context>>) {
        return {&group, 1};
      } else {
        return group;
      }
    };
    first.reserve(first.size() + (as_span(rest).size() + ...));
    (first.append_range(std::views::as_rvalue(as_span(rest))), ...);
    return make(std::move(first));
  }

  template <std::same_as<BoundTool<Context>> First, typename... Groups>
    requires(is_group<Groups> && ...)
  [[nodiscard]] static Result<ToolSet> make(First first, Groups... rest) {
    return make(std::vector<BoundTool<Context>>{}, std::move(first),
                std::move(rest)...);
  }

  /// Looks up a tool by exact name, or returns nullptr.
  [[nodiscard]] const BoundTool<Context>*
  find(const std::string_view name) const noexcept {
    if (index_.empty()) {
      return nullptr;
    }
    const std::uint32_t hash = detail::tool_name_hash(name);
    const std::size_t mask = index_.size() - 1U;
    for (std::size_t slot = hash & mask;; slot = (slot + 1U) & mask) {
      const name_slot entry = index_[slot];
      if (entry.index == empty_slot) {
        return nullptr;
      }
      if (entry.hash == hash && tools_[entry.index].name == name) {
        return &tools_[entry.index];
      }
    }
  }

  /// True when a tool with exact name `name` is registered.
  [[nodiscard]] bool contains(const std::string_view name) const noexcept {
    return find(name) != nullptr;
  }

  [[nodiscard]] std::size_t size() const noexcept { return tools_.size(); }

  [[nodiscard]] bool empty() const noexcept { return tools_.empty(); }

  /// Invokes tool `name` with `arguments`, returning unknown_tool_error() if missing.
  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const Text& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, std::string_view{arguments});
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const Json& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, arguments);
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name, Json&& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, std::move(arguments));
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const JsonView& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, arguments);
  }

  template <std::same_as<JsonRef> Ref>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const Ref arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, arguments);
  }

  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const Text& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, std::string_view{arguments});
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const Json& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, arguments);
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    Json&& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, std::move(arguments));
  }

  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const JsonView& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, arguments);
  }

  template <std::same_as<JsonRef> Ref>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const Ref arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, arguments);
  }

  [[nodiscard]] std::span<const BoundTool<Context>> tools() const noexcept {
    return tools_;
  }

  /// Moves out owned tools and resets the set to empty.
  [[nodiscard]] std::vector<BoundTool<Context>> release() noexcept {
    index_.clear();
    return std::exchange(tools_, {});
  }

private:
  [[nodiscard]] std::optional<std::string_view> build_index() {
    if (tools_.empty()) {
      return std::nullopt;
    }
    const std::size_t capacity = std::bit_ceil(tools_.size() * 2U);
    index_.assign(capacity, name_slot{});
    const std::size_t mask = capacity - 1U;
    std::optional<std::string_view> duplicate{};
    for (std::size_t position = 0; position < tools_.size(); ++position) {
      const std::string_view name = tools_[position].name;
      const std::uint32_t hash = detail::tool_name_hash(name);
      for (std::size_t slot = hash & mask;; slot = (slot + 1U) & mask) {
        if (index_[slot].index == empty_slot) {
          index_[slot] = {.hash = hash, .index = static_cast<std::uint32_t>(position)};
          break;
        }
        if (index_[slot].hash == hash && tools_[index_[slot].index].name == name) {
          if (!duplicate || name < *duplicate) {
            duplicate = name;
          }
          break;
        }
      }
    }
    return duplicate;
  }

  template <typename... Arguments>
  [[nodiscard]] Result<Json> call(const std::string_view name,
                                  Arguments&&... arguments) const {
    const BoundTool<Context>* const tool = find(name);
    if (tool == nullptr) [[unlikely]] {
      return std::unexpected(unknown_tool(name));
    }
    return tool->invoke(std::forward<Arguments>(arguments)...);
  }

  [[gnu::cold, gnu::noinline, nodiscard]] Error
  unknown_tool(const std::string_view name) const {
    constexpr std::size_t inline_capacity = 64;
    if (tools_.size() <= inline_capacity) {
      std::array<std::string_view, inline_capacity> names{};
      for (std::size_t i = 0; i < tools_.size(); ++i) {
        names[i] = tools_[i].name;
      }
      return unknown_tool_error(name, std::span{names.data(), tools_.size()});
    }
    std::vector<std::string_view> names(tools_.size());
    std::ranges::transform(tools_, names.begin(), &BoundTool<Context>::name);
    return unknown_tool_error(name, names);
  }

  std::vector<BoundTool<Context>> tools_{};
  // Open-addressed table of indices into tools_ (survives moves with zero fixups).
  std::vector<name_slot> index_{};
};

} // namespace schemacpp
