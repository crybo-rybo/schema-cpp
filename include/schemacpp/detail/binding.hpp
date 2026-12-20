#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <meta>
#include <optional>
#include <schemacpp/bound_tool.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/decode_options.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/decode.hpp>
#include <schemacpp/detail/encode.hpp>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/detail/tools.hpp>
#include <schemacpp/detail/validate.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Reflected tool binding, invocation, and ToolSet dispatch helpers.
namespace schemacpp::detail {

// Validates tool return against schema constraints; returns invalid_result_error().
template <typename Value> [[nodiscard]] Status check_result(const Value& value) {
  decode_report report{};
  if (!validate_value(value, decode_cursor{report}, 0)) {
    return std::unexpected(invalid_result_error(report));
  }
  return {};
}

template <typename Return>
[[nodiscard]] Result<Json> encode_tool_value(Return&& value) {
  using Value = std::remove_cvref_t<Return>;
  if constexpr (std::same_as<Value, Json> && std::is_rvalue_reference_v<Return&&> &&
                !std::is_const_v<std::remove_reference_t<Return>>) {
    if (check_json(value.text, 0) != json_validity::valid) [[unlikely]] {
      return std::unexpected(Error{.message = "$ is not valid JSON",
                                   .stage = ErrorStage::result_encoding});
    }
    return std::move(value);
  } else if constexpr (kind_of(^^Value) == value_kind::adapted) {
    auto wire = adapter<Value>::to_wire(value);
    if (!wire) {
      decode_report report{};
      decode_cursor{report}.reject(wire.error());
      return std::unexpected(invalid_result_error(report));
    }
    return encode_tool_value(std::move(*wire));
  } else {
    if constexpr (has_checks_v<Value>) {
      if (auto valid = check_result<Value>(value); !valid) {
        return std::unexpected(std::move(valid.error()));
      }
    }
    auto encoded = encode_value<Value>(value);
    if (!encoded) {
      encoded.error().stage = ErrorStage::result_encoding;
    }
    return encoded;
  }
}

[[nodiscard]] inline Json acknowledgment() { return Json{.text = "{}"}; }

template <typename Return>
  requires(result_type_problem(^^std::remove_cvref_t<Return>).empty())
[[nodiscard]] Result<Json> encode_handler_result(Return&& result) {
  using ResultType = std::remove_cvref_t<Return>;
  if constexpr (expected_traits<ResultType>::recognized) {
    if (!result) {
      return tool_failure(std::forward<Return>(result).error(), ErrorStage::handler);
    }
    if constexpr (is_acknowledgment(^^ResultType)) {
      return acknowledgment();
    } else {
      return encode_tool_value(*std::forward<Return>(result));
    }
  } else {
    return encode_tool_value(std::forward<Return>(result));
  }
}

template <typename Body> [[nodiscard]] Result<Json> run_tool(Body&& body) {
  using Return = decltype(std::forward<Body>(body)());
  if constexpr (std::is_void_v<Return>) {
    std::forward<Body>(body)();
    return acknowledgment();
  } else {
    return encode_handler_result(std::forward<Body>(body)());
  }
}

struct no_context {};

template <typename Context>
using context_argument_t =
    std::conditional_t<std::is_void_v<Context>, no_context, Context>;

[[nodiscard]] constexpr bool is_default_options(const DecodeOptions& options) noexcept {
  return !options.coerce_scalars && !options.coerce_structures &&
         !options.validate_defaults && !options.reject_duplicate_keys &&
         !options.canonicalize_json && !options.require_all_members;
}

template <typename Args, bool DefaultOptions>
[[nodiscard]] Result<Args> decode_tool_arguments(const json_node input,
                                                 const DecodeOptions& options) {
  if constexpr (std::same_as<Args, no_arguments>) {
    if (input.kind() == JsonKind::object && input.size() == 0U) [[likely]] {
      return no_arguments{};
    }
  }
  if constexpr (DefaultOptions) {
    return detail::decode<Args>(input, DecodeOptions{});
  } else {
    return detail::decode<Args>(input, options);
  }
}

template <typename Args, typename Context, bool DefaultOptions, typename Callable>
[[nodiscard]] Result<Json>
invoke_custom_handler(const Callable& callable,
                      [[maybe_unused]] const context_argument_t<Context>& context,
                      const json_node input, const DecodeOptions& options) {
  auto arguments = decode_tool_arguments<Args, DefaultOptions>(input, options);
  if (!arguments) {
    return argument_failure(std::move(arguments.error()));
  }
  return run_tool([&]() -> decltype(auto) {
    if constexpr (takes_context_first<Callable, Context, Args>) {
      return std::invoke(callable, context, std::move(*arguments));
    } else {
      return std::invoke(callable, std::move(*arguments));
    }
  });
}

// Invokes stored callable as const; contextual overload wins if both match.
template <typename Args, typename Context, typename Handler>
[[nodiscard]] ToolFunction<Context>
make_tool_handler(Handler&& handler, const DecodeOptions& options = {}) {
  using Callable = std::decay_t<Handler>;
  if (is_default_options(options)) {
    if constexpr (std::is_void_v<Context>) {
      return ToolFunction<Context>{
          std::in_place_type<json_node>,
          [callable = Callable{std::forward<Handler>(handler)}](
              const json_node input) -> Result<Json> {
            return invoke_custom_handler<Args, Context, true>(callable, no_context{},
                                                              input, {});
          }};
    } else {
      return ToolFunction<Context>{
          std::in_place_type<json_node>,
          [callable = Callable{std::forward<Handler>(handler)}](
              const Context& context, const json_node input) -> Result<Json> {
            return invoke_custom_handler<Args, Context, true>(callable, context, input,
                                                              {});
          }};
    }
  }
  if constexpr (std::is_void_v<Context>) {
    return ToolFunction<Context>{std::in_place_type<json_node>,
                                 [callable = Callable{std::forward<Handler>(handler)},
                                  options](const json_node input) -> Result<Json> {
                                   return invoke_custom_handler<Args, Context, false>(
                                       callable, no_context{}, input, options);
                                 }};
  } else {
    return ToolFunction<Context>{
        std::in_place_type<json_node>,
        [callable = Callable{std::forward<Handler>(handler)},
         options](const Context& context, const json_node input) -> Result<Json> {
          return invoke_custom_handler<Args, Context, false>(callable, context, input,
                                                             options);
        }};
  }
}

// Call helpers depend only on Function, Context, and Args (whose identity encodes
// TU-local parameter facts; see bound_function in tools.hpp).
template <std::meta::info Function, typename Context, std::size_t Position>
decltype(auto) supply_parameter(const Context& context) {
  constexpr auto type =
      std::meta::type_of(std::meta::parameters_of(Function)[Position]);
  if constexpr (has_supplier(type, ^^Context)) {
    return supplier<typename[:plain_type(type):], Context>::supply(context);
  } else {
    return (context);
  }
}

// Supplies context parameters in declaration order, short-circuiting on Result error
// (refused by apply() via refusal_problem).
template <std::meta::info Function, typename Context, typename Return,
          std::size_t Next = 0, typename Use, typename... Supplied>
Return supply_then([[maybe_unused]] const context_argument_t<Context>& context,
                   Use&& use, Supplied&&... supplied) {
  if constexpr (Next == supplied_positions_of(Function, ^^Context).size()) {
    return std::forward<Use>(use)(std::forward<Supplied>(supplied)...);
  } else {
    decltype(auto) value =
        supply_parameter<Function, Context,
                         supplied_positions_of(Function, ^^Context)[Next]>(context);
    using Value = decltype(value);
    if constexpr (is_result_type(^^Value)) {
      if (!value) {
        return tool_failure(std::forward<Value>(value).error(), ErrorStage::supplier);
      }
      return supply_then<Function, Context, Return, Next + 1>(
          context, std::forward<Use>(use), std::forward<Supplied>(supplied)...,
          *std::forward<Value>(value));
    } else {
      return supply_then<Function, Context, Return, Next + 1>(
          context, std::forward<Use>(use), std::forward<Supplied>(supplied)...,
          std::forward<Value>(value));
    }
  }
}

template <std::meta::info Function, typename Object, typename... Values>
decltype(auto) call_on_object([[maybe_unused]] Object* object, Values&&... values) {
  if constexpr (std::meta::is_class_member(Function) &&
                !std::meta::is_static_member(Function)) {
    return object->[:Function:](std::forward<Values>(values)...);
  } else {
    return [:Function:](std::forward<Values>(values)...);
  }
}

consteval std::size_t required_argument_count(const std::meta::info arguments) {
  const auto members = data_members_of(plain_type(arguments));
  return static_cast<std::size_t>(std::ranges::find_if(members, is_defaulted_argument) -
                                  members.begin());
}

template <std::meta::info Member, typename Args>
[[nodiscard]] constexpr auto& held_argument(Args& arguments) noexcept {
  if constexpr (is_defaulted_argument(Member)) {
    return *arguments.[:Member:];
  } else {
    return arguments.[:Member:];
  }
}

// Function template rather than generic lambda: GCC 16 instantiates both branches of an
// if constexpr on an enclosing template parameter inside a generic lambda.
template <std::meta::info Function, typename Context, std::size_t Position,
          typename Args, typename... Supplied>
[[nodiscard]] constexpr decltype(auto)
call_argument([[maybe_unused]] Args& arguments,
              [[maybe_unused]] Supplied&&... supplied) noexcept {
  constexpr auto source = parameter_source_of(Function, ^^Context, Position);
  if constexpr (source.supplied) {
    return std::forward<Supplied...[source.ordinal]>(supplied...[source.ordinal]);
  } else if constexpr (arguments_form_of(Function, ^^Context) ==
                       arguments_form::aggregate) {
    return std::move(arguments);
  } else {
    return std::move(
        held_argument<declared_members_v<Args>[source.ordinal]>(arguments));
  }
}

template <std::meta::info Function, typename Context, std::size_t Count,
          typename Object, typename Args, typename... Supplied>
decltype(auto) call_with_leading(Object* object, [[maybe_unused]] Args& arguments,
                                 [[maybe_unused]] Supplied&&... supplied) {
  constexpr std::size_t first = object_parameter_count(Function);
  return [&]<std::size_t... Index>(std::index_sequence<Index...>) -> decltype(auto) {
    return call_on_object<Function>(
        object, call_argument<Function, Context, first + Index>(
                    arguments, std::forward<Supplied>(supplied)...)...);
  }(std::make_index_sequence<passed_parameter_count(Function, ^^Context, Count)>{});
}

// Stops at the first missing defaulted argument; later ones are rejected on decode.
template <std::meta::info Function, typename Context, std::size_t Count,
          typename Object, typename Args, typename... Supplied>
decltype(auto) call_with_given(Object* object, Args& arguments,
                               Supplied&&... supplied) {
  static constexpr auto members = declared_members_v<Args>;
  if constexpr (Count < members.size()) {
    if (arguments.[:members[Count]:].has_value()) {
      return call_with_given<Function, Context, Count + 1>(
          object, arguments, std::forward<Supplied>(supplied)...);
    }
  }
  return call_with_leading<Function, Context, Count>(
      object, arguments, std::forward<Supplied>(supplied)...);
}

template <std::meta::info Function, typename Context, typename Object, typename Args,
          typename... Supplied>
decltype(auto) apply_function(Object* object, Args& arguments, Supplied&&... supplied) {
  constexpr auto form = arguments_form_of(Function, ^^Context);
  if constexpr (form == arguments_form::none) {
    return call_with_leading<Function, Context, 0>(object, arguments,
                                                   std::forward<Supplied>(supplied)...);
  } else if constexpr (form == arguments_form::aggregate) {
    return call_with_leading<Function, Context, 1>(object, arguments,
                                                   std::forward<Supplied>(supplied)...);
  } else {
    return call_with_given<Function, Context, required_argument_count(^^Args)>(
        object, arguments, std::forward<Supplied>(supplied)...);
  }
}

template <typename Binding, typename Object>
consteval std::string_view object_diagnostic(const std::string_view api,
                                             const std::string_view call) {
  if constexpr (is_bound_v<Binding>) {
    const auto function = Binding::function;
    auto reason = member_call_problem(function, ^^Object);
    if (reason.empty()) {
      return {};
    }
    if (std::is_void_v<Object> && std::meta::is_public(function)) {
      reason += "; pass one, as " + owned_text(call);
    }
    return static_string(call_diagnostic(api, function, reason));
  }
  return {};
}

template <typename Binding> consteval std::string_view refusal_diagnostic() {
  if constexpr (is_bound_v<Binding>) {
    const auto function = Binding::function;
    const auto reason = refusal_problem(function, Binding::context);
    if (!reason.empty()) {
      return static_string(call_diagnostic("schemacpp::apply", function,
                                           entity_name(function) + " " + reason));
    }
  }
  return {};
}

// Skips body on invalid binding so only the primary static_assert fires.
template <typename Binding, typename Context, typename Object, typename Args>
decltype(auto) apply_binding(Object* object, const context_argument_t<Context>& context,
                             Args& arguments) {
  constexpr std::string_view problem = object_diagnostic<Binding, Object>(
      "schemacpp::apply", std::is_void_v<Context>
                              ? "apply(object, arguments)"
                              : "apply(object, context, arguments)");
  static_assert(problem.empty(), problem);
  constexpr std::string_view refusal = refusal_diagnostic<Binding>();
  static_assert(refusal.empty(), refusal);
  if constexpr (is_bound_v<Binding> && problem.empty() && refusal.empty()) {
    using Return = typename[:std::meta::return_type_of(Binding::function):];
    return supply_then<Binding::function, Context, Return>(
        context, [&](auto&&... supplied) -> Return {
          return apply_function<Binding::function, Context>(
              object, arguments, std::forward<decltype(supplied)>(supplied)...);
        });
  }
}

// Wraps lvalue refs in reference_wrapper since Result cannot hold references.
template <typename Return>
using held_return_t =
    std::conditional_t<std::is_lvalue_reference_v<Return>,
                       std::reference_wrapper<std::remove_reference_t<Return>>,
                       std::remove_reference_t<Return>>;

// Function template rather than generic lambda for the same GCC 16 reason as
// call_argument.
template <typename Applied, typename Call>
[[nodiscard]] Applied hold_result(Call&& call) {
  if constexpr (std::is_void_v<decltype(std::forward<Call>(call)())>) {
    std::forward<Call>(call)();
    return {};
  } else {
    return Applied{std::in_place, std::forward<Call>(call)()};
  }
}

template <typename Binding, typename Context, typename Object, typename Args>
auto try_apply_binding(Object* object, const context_argument_t<Context>& context,
                       Args& arguments) {
  constexpr std::string_view problem = object_diagnostic<Binding, Object>(
      "schemacpp::try_apply", std::is_void_v<Context>
                                  ? "try_apply(object, arguments)"
                                  : "try_apply(object, context, arguments)");
  static_assert(problem.empty(), problem);
  if constexpr (is_bound_v<Binding> && problem.empty()) {
    using Return = typename[:std::meta::return_type_of(Binding::function):];
    using Applied = Result<held_return_t<Return>>;
    return supply_then<Binding::function, Context, Applied>(
        context, [&](auto&&... supplied) -> Applied {
          return hold_result<Applied>([&]() -> decltype(auto) {
            return apply_function<Binding::function, Context>(
                object, arguments, std::forward<decltype(supplied)>(supplied)...);
          });
        });
  }
}

template <typename Tool, typename Context, bool DefaultOptions, typename Object>
[[nodiscard]] Result<Json>
invoke_bound_function(Object* const object, const context_argument_t<Context>& context,
                      const json_node input, const DecodeOptions& options) {
  using Binding = typename Tool::binding;
  using Args = function_arguments_t<Binding>;
  auto arguments = decode_tool_arguments<Args, DefaultOptions>(input, options);
  if (!arguments) {
    return argument_failure(std::move(arguments.error()));
  }
  return supply_then<Binding::function, Context, Result<Json>>(
      context, [&](auto&&... supplied) -> Result<Json> {
        return run_tool([&]() -> decltype(auto) {
          return apply_function<Binding::function, Context>(
              object, *arguments, std::forward<decltype(supplied)>(supplied)...);
        });
      });
}

template <typename Tool, typename Context>
[[nodiscard]] ToolFunction<Context>
make_free_function_handler(const DecodeOptions& options) {
  if (is_default_options(options)) {
    if constexpr (std::is_void_v<Context>) {
      return ToolFunction<Context>{
          std::in_place_type<json_node>, +[](const json_node input) -> Result<Json> {
            return invoke_bound_function<Tool, Context, true>(
                static_cast<void*>(nullptr), no_context{}, input, {});
          }};
    } else {
      return ToolFunction<Context>{
          std::in_place_type<json_node>,
          +[](const Context& context, const json_node input) -> Result<Json> {
            return invoke_bound_function<Tool, Context, true>(
                static_cast<void*>(nullptr), context, input, {});
          }};
    }
  }
  if constexpr (std::is_void_v<Context>) {
    return ToolFunction<Context>{std::in_place_type<json_node>,
                                 [options](const json_node input) -> Result<Json> {
                                   return invoke_bound_function<Tool, Context, false>(
                                       static_cast<void*>(nullptr), no_context{}, input,
                                       options);
                                 }};
  } else {
    return ToolFunction<Context>{
        std::in_place_type<json_node>,
        [options](const Context& context, const json_node input) -> Result<Json> {
          return invoke_bound_function<Tool, Context, false>(
              static_cast<void*>(nullptr), context, input, options);
        }};
  }
}

template <typename Tool, typename Context, typename Object>
[[nodiscard]] ToolFunction<Context>
make_member_function_handler(std::shared_ptr<Object> object,
                             const DecodeOptions& options) {
  if (is_default_options(options)) {
    if constexpr (std::is_void_v<Context>) {
      return ToolFunction<Context>{
          std::in_place_type<json_node>,
          [object = std::move(object)](const json_node input) -> Result<Json> {
            return invoke_bound_function<Tool, Context, true>(object.get(),
                                                              no_context{}, input, {});
          }};
    } else {
      return ToolFunction<Context>{
          std::in_place_type<json_node>,
          [object = std::move(object)](const Context& context,
                                       const json_node input) -> Result<Json> {
            return invoke_bound_function<Tool, Context, true>(object.get(), context,
                                                              input, {});
          }};
    }
  }
  if constexpr (std::is_void_v<Context>) {
    return ToolFunction<Context>{
        std::in_place_type<json_node>,
        [object = std::move(object), options](const json_node input) -> Result<Json> {
          return invoke_bound_function<Tool, Context, false>(object.get(), no_context{},
                                                             input, options);
        }};
  } else {
    return ToolFunction<Context>{
        std::in_place_type<json_node>,
        [object = std::move(object), options](const Context& context,
                                              const json_node input) -> Result<Json> {
          return invoke_bound_function<Tool, Context, false>(object.get(), context,
                                                             input, options);
        }};
  }
}

// Shares toolbox ownership (mutable via pointer); decodes before running suppliers.
template <typename Tool, typename Context, typename Object>
[[nodiscard]] ToolFunction<Context>
make_function_handler(std::shared_ptr<Object> object,
                      const DecodeOptions& options = {}) {
  constexpr auto fn = Tool::binding::function;
  if constexpr (std::meta::is_class_member(fn) && !std::meta::is_static_member(fn)) {
    return make_member_function_handler<Tool, Context>(std::move(object), options);
  } else {
    return make_free_function_handler<Tool, Context>(options);
  }
}

// Empty view for void/Status (no output schema).
template <std::meta::info ResultType, SchemaMode Mode>
consteval std::string_view output_schema_of() {
  if constexpr (is_acknowledgment(ResultType)) {
    return {};
  } else {
    return schema_v<typename[:plain_type(result_value_type(ResultType)):], Mode>;
  }
}

template <typename Tool, SchemaMode Mode>
[[nodiscard]] constexpr ToolDescriptor tool_descriptor() {
  return ToolDescriptor{
      .name = Tool::name,
      .description = Tool::description,
      .input_schema =
          input_schema_v<function_arguments_t<typename Tool::binding>, Mode>,
      .output_schema =
          output_schema_of<std::meta::return_type_of(Tool::binding::function), Mode>(),
      .title = Tool::title,
      .deprecated = Tool::deprecated,
  };
}

template <typename Context>
[[nodiscard]] BoundTool<Context> bind_descriptor(const ToolDescriptor& descriptor,
                                                 ToolFunction<Context> handler) {
  return BoundTool<Context>{
      .name = std::string{descriptor.name},
      .description = std::string{descriptor.description},
      .input_schema = Json{.text = std::string{descriptor.input_schema}},
      .output_schema =
          descriptor.output_schema.empty()
              ? std::nullopt
              : std::optional{Json{.text = std::string{descriptor.output_schema}}},
      .invoke = std::move(handler),
      .title = std::string{descriptor.title},
      .deprecated = descriptor.deprecated,
  };
}

template <typename Context, SchemaMode Mode, typename... Tools, typename Object>
[[nodiscard]] std::vector<BoundTool<Context>>
bound_tools(tool_set<Tools...>, const std::shared_ptr<Object>& object,
            const DecodeOptions& options = {}) {
  std::vector<BoundTool<Context>> tools{};
  tools.reserve(sizeof...(Tools));
  (tools.push_back(bind_descriptor<Context>(
       tool_descriptor<Tools, Mode>(),
       make_function_handler<Tools, Context>(object, options))),
   ...);
  return tools;
}

template <SchemaMode Mode, typename... Tools>
[[nodiscard]] constexpr std::array<ToolDescriptor, sizeof...(Tools)>
tool_descriptors(tool_set<Tools...>) {
  return {tool_descriptor<Tools, Mode>()...};
}

// Host-only errors (no model_message) for invalid ToolSet setup.
[[nodiscard]] inline Error refused_tool_error(const std::string_view prefix,
                                              const std::string_view name,
                                              const std::string_view suffix = {}) {
  std::string message{prefix};
  append_json_string(message, name);
  message += suffix;
  return Error{.message = std::move(message)};
}

[[nodiscard]] inline Error duplicate_tool_error(const std::string_view name) {
  return refused_tool_error("two tools are named ", name);
}

[[nodiscard]] inline Error missing_handler_error(const std::string_view name) {
  return refused_tool_error("tool ", name, " has no handler");
}

} // namespace schemacpp::detail
