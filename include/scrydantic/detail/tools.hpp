#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/detail/annotation_rules.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/failure.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/keywords.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Consteval model for bound functions and tools; binding.hpp emits runtime handlers.
namespace scrydantic {

template <typename Parameter, typename Context> struct supplier;

} // namespace scrydantic

namespace scrydantic::detail {

// Catches annotations_of exceptions on templates and namespace aliases.
consteval std::vector<std::meta::info>
annotations_or_none(const std::meta::info entity) {
  try {
    return std::meta::annotations_of(entity);
  } catch (const std::meta::exception&) {
    return {};
  }
}

consteval bool is_annotated(const std::meta::info entity, const std::meta::info what) {
  for (const auto annotation : annotations_or_none(entity)) {
    if (annotation_matches(annotation, what)) {
      return true;
    }
  }
  return false;
}

consteval std::vector<std::meta::info>
annotated_functions_of(const std::meta::info scope, const std::meta::info what) {
  std::vector<std::meta::info> functions{};
  for (const auto member :
       std::meta::members_of(scope, std::meta::access_context::unchecked())) {
    if (std::meta::is_function(member) && is_annotated(member, what)) {
      functions.push_back(member);
    }
  }
  return functions;
}

consteval std::string_view tool_name_of(const std::meta::info function) {
  if (const auto annotated = annotated_text(function, ^^name)) {
    return *annotated;
  }
  return std::meta::identifier_of(function);
}

consteval std::string_view tool_description_of(const std::meta::info function) {
  return *annotated_text(function, ^^tool);
}

consteval bool has_context(const std::meta::info context) {
  return std::meta::dealias(context) != ^^void;
}

consteval std::meta::info context_parameter_type(const std::meta::info context) {
  return std::meta::add_lvalue_reference(
      std::meta::add_const(std::meta::dealias(context)));
}

consteval bool is_context_parameter(const std::meta::info parameter,
                                    const std::meta::info context) {
  return has_context(context) && std::meta::dealias(std::meta::type_of(parameter)) ==
                                     context_parameter_type(context);
}

consteval bool has_explicit_object(const std::meta::info function) {
  const auto parameters = std::meta::parameters_of(function);
  return !parameters.empty() &&
         std::meta::is_explicit_object_parameter(parameters.front());
}

consteval std::size_t object_parameter_count(const std::meta::info function) {
  return has_explicit_object(function) ? 1U : 0U;
}

consteval std::meta::info supplier_of(const std::meta::info type,
                                      const std::meta::info context) {
  // Parenthesized for clang-format (does not understand ^^).
  return std::meta::substitute((^^supplier),
                               {plain_type(type), std::meta::dealias(context)});
}

consteval bool has_supplier(const std::meta::info type, const std::meta::info context) {
  return has_context(context) && is_complete_class(supplier_of(type, context));
}

consteval bool is_supplied(const std::meta::info function,
                           const std::meta::info context, const std::size_t index) {
  const auto parameters = std::meta::parameters_of(function);
  const auto first = object_parameter_count(function);
  return index >= first &&
         ((index == first && is_context_parameter(parameters[index], context)) ||
          has_supplier(std::meta::type_of(parameters[index]), context));
}

consteval std::vector<std::size_t> parameter_positions(const std::meta::info function,
                                                       const std::meta::info context,
                                                       const bool supplied) {
  std::vector<std::size_t> positions{};
  const auto count = std::meta::parameters_of(function).size();
  for (auto index = object_parameter_count(function); index < count; ++index) {
    if (is_supplied(function, context, index) == supplied) {
      positions.push_back(index);
    }
  }
  return positions;
}

consteval std::vector<std::size_t>
supplied_positions_of(const std::meta::info function, const std::meta::info context) {
  return parameter_positions(function, context, true);
}

consteval std::vector<std::size_t> value_positions_of(const std::meta::info function,
                                                      const std::meta::info context) {
  return parameter_positions(function, context, false);
}

consteval std::vector<std::meta::info>
value_parameters_of(const std::meta::info function, const std::meta::info context) {
  const auto parameters = std::meta::parameters_of(function);
  std::vector<std::meta::info> values{};
  for (const auto position : value_positions_of(function, context)) {
    values.push_back(parameters[position]);
  }
  return values;
}

template <typename Supplier, typename Context>
using supply_result_t = decltype(Supplier::supply(std::declval<const Context&>()));

template <typename Returned> using result_value_t = decltype(*std::declval<Returned>());

consteval std::meta::info supply_result_of(const std::meta::info type,
                                           const std::meta::info context) {
  const std::vector arguments{supplier_of(type, context), std::meta::dealias(context)};
  // Parenthesized for clang-format (does not understand ^^).
  const auto result = (^^supply_result_t);
  return std::meta::can_substitute(result, arguments)
             ? std::meta::dealias(std::meta::substitute(result, arguments))
             : std::meta::info{};
}

struct parameter_source {
  bool supplied{};
  std::size_t ordinal{};
};

consteval parameter_source parameter_source_of(const std::meta::info function,
                                               const std::meta::info context,
                                               const std::size_t position) {
  parameter_source source{.supplied = is_supplied(function, context, position)};
  for (auto index = object_parameter_count(function); index < position; ++index) {
    if (is_supplied(function, context, index) == source.supplied) {
      ++source.ordinal;
    }
  }
  return source;
}

consteval std::size_t passed_parameter_count(const std::meta::info function,
                                             const std::meta::info context,
                                             const std::size_t values) {
  const auto positions = value_positions_of(function, context);
  return (values < positions.size() ? positions[values]
                                    : std::meta::parameters_of(function).size()) -
         object_parameter_count(function);
}

enum class arguments_form : std::uint8_t {
  none,
  aggregate,
  synthesized,
};

consteval arguments_form arguments_form_of(const std::meta::info function,
                                           const std::meta::info context) {
  const auto values = value_parameters_of(function, context);
  if (values.empty()) {
    return arguments_form::none;
  }
  if (values.size() == 1 &&
      kind_of(std::meta::type_of(values.front())) == value_kind::aggregate) {
    return arguments_form::aggregate;
  }
  return arguments_form::synthesized;
}

struct no_arguments {};

consteval std::string synthesized_member_list(const std::meta::info function,
                                              const std::meta::info context) {
  std::string list{};
  if (arguments_form_of(function, context) == arguments_form::synthesized) {
    for (const auto parameter : value_parameters_of(function, context)) {
      list += owned_text(std::meta::identifier_of(parameter));
      list.push_back(',');
    }
  }
  return list;
}

template <auto... Annotations> struct member_annotations {};

consteval std::vector<std::meta::info>
synthesized_member_annotations(const std::meta::info function,
                               const std::meta::info context) {
  std::vector<std::meta::info> members{};
  if (arguments_form_of(function, context) == arguments_form::synthesized) {
    for (const auto parameter : value_parameters_of(function, context)) {
      std::vector<std::meta::info> carried{};
      for (const auto annotation : std::meta::annotations_of(parameter)) {
        carried.push_back(std::meta::constant_of(annotation));
      }
      if (std::meta::has_default_argument(parameter)) {
        carried.push_back(std::meta::reflect_constant(defaulted_argument_t{}));
      }
      members.push_back(std::meta::substitute(^^member_annotations, carried));
    }
  }
  return members;
}

consteval std::string supplied_parameter_marks(const std::meta::info function,
                                               const std::meta::info context) {
  std::string marks{};
  if (has_context(context)) {
    const auto count = std::meta::parameters_of(function).size();
    for (std::size_t index = 0; index < count; ++index) {
      marks.push_back(is_supplied(function, context, index) ? '1' : '0');
    }
  }
  return marks;
}

template <std::meta::info Text>
inline constexpr std::string_view constant_text_v{[:Text:], sizeof([:Text:]) - 1U};

// Records TU-local declarations (Members, Annotations, Supplied) as template arguments
// so GCC mangling separates TUs with differing declarations (defaults stay per-TU).
template <std::meta::info Function, std::meta::info Context, std::meta::info Members,
          std::meta::info Supplied, typename... Annotations>
struct bound_function {
  static constexpr std::meta::info function = Function;
  static constexpr std::meta::info context = Context;
  static constexpr std::string_view members = constant_text_v<Members>;
  static constexpr std::array<std::meta::info, sizeof...(Annotations)> annotations{
      ^^Annotations...};
};

// Captures binding diagnostics at declaration time before later instantiations.
template <std::meta::info Diagnostic> struct unbound_function {};

template <typename Binding> inline constexpr bool is_bound_v = true;

template <std::meta::info Diagnostic>
inline constexpr bool is_bound_v<unbound_function<Diagnostic>> = false;

// Capture the catalog metadata in the type. Declarations visible in another
// translation unit may carry different annotations on this same function.
template <typename Binding, std::meta::info Name, std::meta::info Description,
          std::meta::info Title, bool Deprecated>
struct bound_tool {
  using binding = Binding;
  static constexpr std::string_view name = constant_text_v<Name>;
  static constexpr std::string_view description = constant_text_v<Description>;
  static constexpr std::string_view title = constant_text_v<Title>;
  static constexpr bool deprecated = Deprecated;
};

// Records ordered bound_tool set in mangling as TU-visible declarations can differ.
template <typename... Tools> struct tool_set {};

// Defaulted parameters become optional<T> + defaulted_argument_t.
template <typename Binding> struct synthesized_arguments {
  struct type;

  consteval {
    std::vector<std::meta::info> members{};
    std::size_t position = 0;
    for (const auto parameter :
         value_parameters_of(Binding::function, Binding::context)) {
      std::string name{};
      for (; Binding::members[position] != ','; ++position) {
        name.push_back(Binding::members[position]);
      }
      ++position;
      std::meta::data_member_options options{};
      options.name = name;
      options.annotations =
          std::meta::template_arguments_of(Binding::annotations[members.size()]);
      const bool defaulted = std::ranges::any_of(
          options.annotations, [](const std::meta::info annotation) {
            return plain_type(std::meta::type_of(annotation)) ==
                   (^^defaulted_argument_t);
          });
      const auto type = plain_type(std::meta::type_of(parameter));
      members.push_back(
          std::meta::data_member_spec(defaulted ? std::meta::substitute(^^std::optional,
                                                                        {
                                                                            type})
                                                : type,
                                      options));
    }
    std::meta::define_aggregate(^^type, members);
  }
};

template <typename Binding> consteval std::meta::info arguments_type() {
  constexpr auto form = arguments_form_of(Binding::function, Binding::context);
  if constexpr (form == arguments_form::none) {
    return ^^no_arguments;
  } else if constexpr (form == arguments_form::aggregate) {
    return plain_type(std::meta::type_of(
        value_parameters_of(Binding::function, Binding::context).front()));
  } else {
    return ^^typename synthesized_arguments<Binding>::type;
  }
}

// Wrapper struct rather than splice alias: GCC 16 cannot mangle function signatures
// containing a splice.
template <typename Binding> struct function_arguments {
  using type = typename[:arguments_type<Binding>():];
};

template <std::meta::info Diagnostic>
struct function_arguments<unbound_function<Diagnostic>> {
  static_assert(constant_text_v<Diagnostic>.empty(), constant_text_v<Diagnostic>);
  using type = no_arguments;
};

template <typename Binding>
using function_arguments_t = typename function_arguments<Binding>::type;

// Qualified name without the function signature display_string_of adds.
consteval std::string entity_name(const std::meta::info entity) {
  const auto own = std::meta::has_identifier(entity)
                       ? owned_text(std::meta::identifier_of(entity))
                       : display(entity);
  if (entity == ^^::) {
    return own;
  }
  const auto parent = std::meta::parent_of(entity);
  if (std::meta::is_type(parent)) {
    return display(parent) + "::" + own;
  }
  if (std::meta::is_namespace(parent) && parent != (^^::) &&
      std::meta::has_identifier(parent)) {
    return entity_name(parent) + "::" + own;
  }
  return own;
}

consteval std::string key_annotation_problem(const annotation_set& annotations) {
  if (annotations.has<^^flatten_t>()) {
    return "carries scrydantic::flatten, which applies to data members";
  }
  if (annotations.has<^^rename_all>()) {
    return "carries scrydantic::rename_all, which applies to classes and enums; a "
           "tool's arguments keep the names of its parameters";
  }
  return {};
}

consteval std::string
tool_misplaced_annotation_problem(const annotation_set& annotations) {
  if (const auto annotation = annotations.misplaced; annotation != std::meta::info{}) {
    if (is_constraint(annotation)) {
      return "carries " + owned_text(constraint_name(annotation)) +
             ", which applies to data members";
    }
    if (annotation_matches(annotation, ^^check_t)) {
      return "carries scrydantic::check, which applies to data members and classes";
    }
    if (annotation_matches(annotation, ^^validator_t)) {
      return "carries scrydantic::validator, which applies to validator member "
             "functions of a reflected class";
    }
    if (annotation_matches(annotation, ^^transparent_t)) {
      return "carries scrydantic::transparent, which applies to class types";
    }
    if (annotation_matches(annotation, ^^default_on_error_t)) {
      return "carries scrydantic::default_on_error, which applies to data members "
             "and classes";
    }
    if (const auto name = extra_keyword_name(annotation); !name.empty()) {
      return "carries " + owned_text(name) +
             ", which applies to data members and classes";
    }
    return "carries " + own_annotation_name(annotation) +
           ", which does not apply to functions";
  }
  return extra_keywords_problem(annotations);
}

consteval std::string tool_annotation_problem(const std::meta::info function) {
  const annotation_set annotations{function, on_tool};
  if (annotations.duplicate<^^tool>()) {
    return "has more than one scrydantic::tool annotation";
  }
  if (annotations.duplicate<^^name>()) {
    return "has more than one scrydantic::name annotation";
  }
  if (annotations.has<^^description>() || annotations.has_class_annotation() ||
      annotations.has<^^skip_null_t>() || annotations.has<^^emit_null_t>()) {
    return "carries a codec annotation (description, tag, tag_key, default_tag, "
           "skip_null, emit_null, or ignore_unknown), which applies to data members "
           "or classes; a tool's description is its scrydantic::tool text";
  }
  if (auto reason = key_annotation_problem(annotations); !reason.empty()) {
    return reason;
  }
  if (auto reason = tool_misplaced_annotation_problem(annotations); !reason.empty()) {
    return reason;
  }
  if (!annotations.has<^^name>() && !std::meta::has_identifier(function)) {
    return "has no identifier to name the tool after; give it a "
           "scrydantic::name annotation";
  }
  return annotation_text_problem(annotations);
}

consteval std::string explicit_object_problem(const std::meta::info function,
                                              const std::meta::info object,
                                              const bool const_object) {
  const auto declared = std::meta::type_of(std::meta::parameters_of(function).front());
  const auto type = std::meta::dealias(declared);
  const auto referred = std::meta::remove_reference(type);
  if (std::meta::is_rvalue_reference_type(type)) {
    return "takes its explicit object parameter by rvalue reference, so an lvalue "
           "object cannot call it";
  }
  if (std::meta::is_lvalue_reference_type(type) && const_object &&
      !std::meta::is_const_type(referred)) {
    return "takes its explicit object parameter by non-const reference, and the "
           "object is const";
  }
  const auto lvalue = const_object ? std::meta::add_const(object) : object;
  if (std::meta::is_convertible_type(std::meta::add_lvalue_reference(lvalue), type)) {
    return {};
  }
  if (!std::meta::is_reference_type(type) && plain_type(type) == object) {
    return "takes its explicit object parameter by value, and " + display(object) +
           " cannot be copy-initialized from an lvalue of " + display(lvalue);
  }
  return "takes its explicit object parameter as " + display(declared) +
         ", which an lvalue of " + display(lvalue) + " does not convert to";
}

consteval std::string uncallable_problem(const std::meta::info function) {
  if (std::meta::is_deleted(function)) {
    return "is deleted";
  }
  if (std::meta::is_constructor(function) || std::meta::is_destructor(function)) {
    return "is a constructor or destructor";
  }
  return {};
}

consteval bool object_has_member(const std::meta::info object,
                                 const std::meta::info function) {
  const auto owner = std::meta::parent_of(function);
  return object == owner ||
         std::meta::is_convertible_type(std::meta::add_pointer(object),
                                        std::meta::add_pointer(owner));
}

consteval std::string binding_problem(const std::meta::info function,
                                      const std::meta::info object,
                                      const bool const_object) {
  if (auto reason = uncallable_problem(function); !reason.empty()) {
    return reason;
  }
  if (std::meta::is_class_member(function) && !std::meta::is_public(function)) {
    return "is not a public member function";
  }
  const bool bound =
      std::meta::is_class_member(function) && !std::meta::is_static_member(function);
  if (!bound) {
    return {};
  }
  if (object == std::meta::info{}) {
    return "is a non-static member function, so it needs an object of " +
           display(std::meta::parent_of(function));
  }
  if (!object_has_member(object, function)) {
    return "is a member function of " + display(std::meta::parent_of(function)) +
           ", which cannot be called on an object of " + display(object);
  }
  if (has_explicit_object(function)) {
    return explicit_object_problem(function, object, const_object);
  }
  if (std::meta::is_rvalue_reference_qualified(function)) {
    return "is &&-qualified, so an lvalue object cannot call it";
  }
  if (const_object && !std::meta::is_const(function)) {
    return "is not a const member function, and the object is const";
  }
  return {};
}

consteval std::string parameter_label(const std::meta::info parameter,
                                      const std::size_t index) {
  return std::meta::has_identifier(parameter)
             ? "parameter `" + owned_text(std::meta::identifier_of(parameter)) + "`"
             : "parameter " + decimal(index + 1U);
}

consteval std::string supplier_problem(const std::meta::info parameter,
                                       const std::meta::info context,
                                       const std::string& label) {
  const auto declared = std::meta::type_of(parameter);
  const auto supplier = display(supplier_of(declared, context));
  const auto result = supply_result_of(declared, context);
  if (result == std::meta::info{}) {
    return "has " + label + ", which " + supplier +
           " supplies, but that supplier has no static supply() that takes a " +
           display(context_parameter_type(context));
  }
  const bool refusable = is_result_type(result);
  // Parenthesized for clang-format (does not understand ^^).
  const auto value = (^^result_value_t);
  const auto passed =
      refusable ? std::meta::dealias(std::meta::substitute(value, {result})) : result;
  if (std::meta::is_convertible_type(passed, declared)) {
    return {};
  }
  return "has " + label + " of type " + display(declared) +
         ", which cannot be initialized from the " +
         (refusable ? "value of the " : "") + display(result) + " that " + supplier +
         "::supply() returns";
}

consteval std::string passing_problem(const std::meta::info function,
                                      const std::meta::info context) {
  const auto parameters = std::meta::parameters_of(function);
  for (std::size_t index = object_parameter_count(function); index < parameters.size();
       ++index) {
    const auto type = std::meta::dealias(std::meta::type_of(parameters[index]));
    const auto label = parameter_label(parameters[index], index);
    if (is_supplied(function, context, index)) {
      auto reason = has_supplier(type, context)
                        ? supplier_problem(parameters[index], context, label)
                        : std::string{};
      if (!reason.empty()) {
        return reason;
      }
      continue;
    }
    if (has_context(context) && plain_type(type) == plain_type(context)) {
      return "has " + label + " of type " + display(plain_type(context)) +
             "; the context is only ever the leading parameter, as " +
             display(context_parameter_type(context));
    }
    const auto referred = std::meta::remove_reference(type);
    if ((std::meta::is_lvalue_reference_type(type) &&
         !std::meta::is_const_type(referred)) ||
        std::meta::is_volatile_type(referred)) {
      return "has " + label + " of type " +
             display(std::meta::type_of(parameters[index])) +
             ", which the decoded arguments cannot bind; take it by value or by "
             "const reference";
    }
  }
  return {};
}

consteval std::string own_annotation_of(const std::meta::info parameter) {
  for (const auto annotation : std::meta::annotations_of(parameter)) {
    if (auto own = own_annotation_name(annotation); !own.empty()) {
      return own;
    }
  }
  return {};
}

consteval std::string unannotated_reason(const std::meta::info function,
                                         const std::meta::info context,
                                         const std::size_t index) {
  const auto type = std::meta::type_of(std::meta::parameters_of(function)[index]);
  if (index < object_parameter_count(function)) {
    return "an explicit object parameter is the object the function is called on";
  }
  if (!is_supplied(function, context, index)) {
    return "this parameter is the whole argument object, so annotate the members of " +
           display(plain_type(type));
  }
  return has_supplier(type, context) ? "the host supplies this parameter, through " +
                                           display(supplier_of(type, context))
                                     : "the call context is the host's to supply";
}

consteval std::string parameter_annotation_problem(const std::meta::info function,
                                                   const std::meta::info context) {
  const auto parameters = std::meta::parameters_of(function);
  const bool synthesized =
      arguments_form_of(function, context) == arguments_form::synthesized;
  for (std::size_t index = 0; index < parameters.size(); ++index) {
    const bool member = synthesized && index >= object_parameter_count(function) &&
                        !is_supplied(function, context, index);
    const auto own = member ? std::string{} : own_annotation_of(parameters[index]);
    if (!own.empty()) {
      return "has " + parameter_label(parameters[index], index) + " carrying " + own +
             ", which applies to an argument; " +
             unannotated_reason(function, context, index);
    }
  }
  return {};
}

consteval std::string supplied_order_problem(const std::meta::info function,
                                             const std::meta::info context) {
  if (arguments_form_of(function, context) != arguments_form::synthesized) {
    return {};
  }
  const auto parameters = std::meta::parameters_of(function);
  std::optional<std::size_t> defaulted{};
  for (std::size_t index = object_parameter_count(function); index < parameters.size();
       ++index) {
    const bool supplied = is_supplied(function, context, index);
    if (supplied && defaulted) {
      return "has " + parameter_label(parameters[index], index) +
             ", which the context supplies, after " +
             parameter_label(parameters[*defaulted], *defaulted) +
             ", which has a default argument; a call that leaves an argument to its "
             "default passes nothing after it, so declare the supplied parameter "
             "before it";
    }
    if (!supplied && !defaulted && std::meta::has_default_argument(parameters[index])) {
      defaulted = index;
    }
  }
  return {};
}

consteval std::string
parameter_keys_problem(const std::vector<std::meta::info>& values,
                       const std::vector<std::size_t>& positions) {
  const auto keys = accepted_keys(values, std::identity{});
  if (const auto conflict =
          first_duplicate(keys, [](const input_key& entry) { return entry.key; })) {
    const auto left = keys[conflict.left].slot;
    const auto right = keys[conflict.right].slot;
    const auto key = owned_text(keys[conflict.left].key);
    if (left == right) {
      return "has " + parameter_label(values[left], positions[left]) +
             " accepting the JSON key \"" + key + "\" more than once";
    }
    return "has " + parameter_label(values[left], positions[left]) + " and " +
           parameter_label(values[right], positions[right]) +
           ", which both map to the JSON key \"" + key + "\"";
  }
  return {};
}

consteval std::string unsupplied_note(const std::meta::info parameter,
                                      const std::meta::info context) {
  const auto type = std::meta::type_of(parameter);
  if (!has_context(context) || kind_of(plain_type(type)) != value_kind::unsupported) {
    return {};
  }
  return ", and " + display(supplier_of(type, context)) +
         " is not defined, so the context does not supply it";
}

// Annotations that shape a data member's place in an object, which a
// parameter, always one argument under one key, does not have.
consteval std::string_view
member_annotation_problem(const annotation_set& annotations) {
  if (annotations.has<^^flatten_t>()) {
    return "carries scrydantic::flatten, which applies to data members; a "
           "parameter is one argument under one key";
  }
  if (annotations.has<^^emit_null_t>()) {
    return "carries scrydantic::emit_null, which undoes a class's skip_null for "
           "one member; a parameter list has no skip_null to undo";
  }
  if (annotations.has<^^skip_t>()) {
    return "carries scrydantic::skip, which applies to data members; every "
           "parameter is an argument, so supply internal state from the "
           "context instead";
  }
  if (annotations.has<^^extra_t>()) {
    return "carries scrydantic::extra, which applies to data members; collect "
           "extension properties in a member of an argument struct";
  }
  return {};
}

consteval std::string arguments_problem(const std::meta::info function,
                                        const std::meta::info context) {
  const auto values = value_parameters_of(function, context);
  const auto positions = value_positions_of(function, context);
  if (arguments_form_of(function, context) == arguments_form::aggregate) {
    const auto reason =
        tool_arguments_problem(plain_type(std::meta::type_of(values.front())));
    return reason.empty()
               ? std::string{}
               : "has " + parameter_label(values.front(), positions.front()) + ": " +
                     reason;
  }
  for (std::size_t index = 0; index < values.size(); ++index) {
    const auto label = parameter_label(values[index], positions[index]);
    if (!std::meta::has_identifier(values[index])) {
      return "has the unnamed " + label +
             "; an argument synthesized from a parameter is named after it";
    }
    const annotation_set annotations{values[index], on_parameter};
    if (const auto reason = member_annotation_problem(annotations); !reason.empty()) {
      return "has " + label + ": " + reason;
    }
    if (annotations.has<^^default_on_error_t>() &&
        std::meta::has_default_argument(values[index])) {
      return "has " + label +
             ": carries scrydantic::default_on_error and has a default argument; "
             "a default argument cannot be used independently of later arguments, "
             "so use an argument struct or a scrydantic::skip_null std::optional "
             "parameter";
    }
    const auto reason = parameter_value_problem(annotations);
    if (!reason.empty()) {
      return "has " + label + ": " + reason + unsupplied_note(values[index], context);
    }
    if (std::meta::has_default_argument(values[index]) &&
        annotations.has<^^skip_null_t>()) {
      return "has " + label +
             ": carries scrydantic::skip_null and has a default argument; each says "
             "what an argument left out is, so keep the default argument alone";
    }
  }
  if (auto reason = parameter_keys_problem(values, positions); !reason.empty()) {
    return reason;
  }
  // Check merged $defs name collisions across all synthesized parameters.
  schema_graph graph{};
  for (const auto value : values) {
    graph.add(std::meta::type_of(value));
  }
  const auto reason = definition_names_problem(graph.recursive_nodes());
  return reason.empty() ? std::string{} : "has, among its parameters, " + reason;
}

consteval std::string parameters_problem(const std::meta::info function,
                                         const std::meta::info context) {
  auto reason = passing_problem(function, context);
  if (reason.empty()) {
    reason = parameter_annotation_problem(function, context);
  }
  if (reason.empty()) {
    reason = supplied_order_problem(function, context);
  }
  if (reason.empty()) {
    reason = arguments_problem(function, context);
  }
  return reason;
}

consteval std::string refusal_problem(const std::meta::info function,
                                      const std::meta::info context) {
  const auto parameters = std::meta::parameters_of(function);
  for (const auto position : supplied_positions_of(function, context)) {
    const auto type = std::meta::type_of(parameters[position]);
    if (has_supplier(type, context) &&
        is_result_type(supply_result_of(type, context))) {
      return "has " + parameter_label(parameters[position], position) + ", which " +
             display(supplier_of(type, context)) +
             " may refuse to supply, and apply() returns only what the function "
             "returns; call try_apply(), which returns the refusal";
    }
  }
  return {};
}

consteval std::string function_problem(const std::meta::info entity,
                                       const std::meta::info context) {
  if (std::meta::is_function_template(entity)) {
    return display(entity) + " is a function template; a binding is of one function "
                             "with one argument object";
  }
  if (!std::meta::is_function(entity)) {
    return display(entity) + " is not a function";
  }
  auto reason = uncallable_problem(entity);
  if (reason.empty()) {
    reason = parameters_problem(entity, context);
  }
  return reason.empty() ? std::string{} : entity_name(entity) + " " + reason;
}

consteval std::string member_call_problem(const std::meta::info entity,
                                          const std::meta::info object_type) {
  if (std::meta::is_function_template(entity)) {
    return display(entity) + " is a function template; a binding is of one function "
                             "with one argument object";
  }
  if (!std::meta::is_function(entity)) {
    return display(entity) + " is not a function";
  }
  std::meta::info object{};
  bool const_object = false;
  if (std::meta::dealias(object_type) != ^^void) {
    object = plain_type(object_type);
    if (!std::meta::is_class_type(object)) {
      return display(object_type) + " is not a class type";
    }
    if (!is_complete_class(object)) {
      return display(object_type) + " is an incomplete type";
    }
    const_object = std::meta::is_const_type(std::meta::remove_reference(object_type));
  }
  const auto reason = binding_problem(entity, object, const_object);
  return reason.empty() ? std::string{} : entity_name(entity) + " " + reason;
}

consteval std::string tool_function_problem(const std::meta::info function,
                                            const std::meta::info toolbox,
                                            const bool const_toolbox,
                                            const std::meta::info context) {
  auto reason = tool_annotation_problem(function);
  if (reason.empty()) {
    reason = binding_problem(function, toolbox, const_toolbox);
  }
  if (reason.empty()) {
    reason = parameters_problem(function, context);
  }
  if (reason.empty()) {
    const auto result = result_type_problem(std::meta::return_type_of(function));
    reason = result.empty() ? std::string{} : "returns " + result;
  }
  return reason.empty() ? std::string{} : entity_name(function) + " " + reason;
}

consteval std::string misplaced_tool_problem(const std::meta::info scope) {
  for (const auto member :
       std::meta::members_of(scope, std::meta::access_context::unchecked())) {
    if (!std::meta::is_function(member) && is_annotated(member, ^^tool)) {
      return entity_name(member) +
             " carries scrydantic::tool, which applies to functions";
    }
  }
  return {};
}

consteval std::string
duplicate_names_problem(const std::vector<std::meta::info>& tools) {
  if (const auto conflict = first_duplicate(tools, tool_name_of)) {
    return display(tools[conflict.left]) + " and " + display(tools[conflict.right]) +
           " are both tools named \"" + owned_text(tool_name_of(tools[conflict.left])) +
           "\"";
  }
  return {};
}

consteval std::string tool_scope_problem(const std::meta::info scope,
                                         const std::meta::info toolbox,
                                         const bool const_toolbox,
                                         const std::meta::info context) {
  if (auto misplaced = misplaced_tool_problem(scope); !misplaced.empty()) {
    return misplaced;
  }
  const auto tools = annotated_functions_of(scope, ^^tool);
  if (tools.empty()) {
    return (toolbox == std::meta::info{} ? "namespace " : "") + entity_name(scope) +
           " declares no function annotated with scrydantic::tool";
  }
  for (const auto function : tools) {
    if (auto reason = tool_function_problem(function, toolbox, const_toolbox, context);
        !reason.empty()) {
      return reason;
    }
  }
  return duplicate_names_problem(tools);
}

consteval std::string toolbox_problem(const std::meta::info type,
                                      const std::meta::info context) {
  const auto toolbox = plain_type(type);
  if (!std::meta::is_class_type(toolbox)) {
    return display(type) + " is not a class type";
  }
  if (!is_complete_class(toolbox)) {
    return display(type) + " is an incomplete type";
  }
  return tool_scope_problem(toolbox, toolbox,
                            std::meta::is_const_type(std::meta::remove_reference(type)),
                            context);
}

consteval std::string entity_problem(const std::meta::info entity,
                                     const std::meta::info context) {
  if (std::meta::is_namespace(entity)) {
    return tool_scope_problem(entity, {}, false, context);
  }
  if (std::meta::is_function(entity)) {
    return is_annotated(entity, ^^tool)
               ? tool_function_problem(entity, {}, false, context)
               : entity_name(entity) + " has no scrydantic::tool annotation";
  }
  if (std::meta::is_type(entity)) {
    return display(entity) + " is a type; bind an object of it as a toolbox instead";
  }
  if (std::meta::is_function_template(entity)) {
    return display(entity) +
           " is a function template; a tool is one function with one schema";
  }
  return display(entity) + " is neither a function nor a namespace";
}

consteval std::meta::info constant_text(const std::string_view text) {
  return std::meta::reflect_constant(
      std::meta::reflect_constant_string(owned_text(text)));
}

// Keys on the class walk's member reflection: GCC 16 mangles ^^Box::f and
// members_of(^^Box) distinctly despite comparing equal.
consteval std::meta::info canonical_function(const std::meta::info function) {
  if (std::meta::is_class_member(function)) {
    for (const auto member : std::meta::members_of(
             std::meta::parent_of(function), std::meta::access_context::unchecked())) {
      if (member == function) {
        return member;
      }
    }
  }
  return function;
}

consteval std::meta::info bound_function_of(const std::meta::info declared,
                                            const std::meta::info context) {
  const auto function = canonical_function(declared);
  std::vector arguments{std::meta::reflect_constant(function),
                        std::meta::reflect_constant(context),
                        constant_text(synthesized_member_list(function, context)),
                        constant_text(supplied_parameter_marks(function, context))};
  arguments.append_range(synthesized_member_annotations(function, context));
  return std::meta::substitute(^^bound_function, arguments);
}

consteval std::meta::info bound_tool_of(const std::meta::info function,
                                        const std::meta::info context) {
  return std::meta::substitute(
      ^^bound_tool,
      {
          bound_function_of(function, context), constant_text(tool_name_of(function)),
          constant_text(tool_description_of(function)),
          constant_text(annotated_text(function, ^^title).value_or("")),
          std::meta::reflect_constant(has_annotation(function, ^^deprecated_t))});
}

consteval std::meta::info tool_set_of(const std::vector<std::meta::info>& functions,
                                      const std::meta::info context) {
  std::vector<std::meta::info> tools{};
  for (const auto function : functions) {
    tools.push_back(bound_tool_of(function, context));
  }
  return std::meta::substitute(^^tool_set, tools);
}

consteval std::string call_diagnostic(const std::string_view api,
                                      const std::meta::info entity,
                                      const std::string& reason) {
  if (reason.empty()) {
    return {};
  }
  const auto shown = std::meta::is_type(entity) ? display(entity) : entity_name(entity);
  return owned_text(api) + "<^^" + shown + ">(): " + reason;
}

template <std::meta::info Entity, typename Context>
consteval std::string_view entity_tools_diagnostic(const std::string_view api) {
  const auto text = call_diagnostic(api, Entity, entity_problem(Entity, ^^Context));
  return text.empty() ? std::string_view{} : static_string(text);
}

template <std::meta::info Function, typename Context>
consteval std::string_view function_arguments_diagnostic(const std::string_view api) {
  const auto text =
      call_diagnostic(api, Function, function_problem(Function, ^^Context));
  return text.empty() ? std::string_view{} : static_string(text);
}

template <std::meta::info Function, typename Object>
consteval std::string_view member_call_diagnostic(const std::string_view api) {
  const auto text =
      call_diagnostic(api, Function, member_call_problem(Function, ^^Object));
  return text.empty() ? std::string_view{} : static_string(text);
}

template <typename Type, typename Context>
consteval std::string_view toolbox_diagnostic() {
  return unsatisfied(display(^^Type), "Toolbox", toolbox_problem(^^Type, ^^Context));
}

// Typed bindings borrow nodes synchronously. Custom view handlers may retain a
// JsonView, so their text calls always build a shared, owning document.
template <typename... Leading> class tool_handler {
  using node_function =
      std::move_only_function<Result<Json>(Leading..., json_node) const>;
  using view_function =
      std::move_only_function<Result<Json>(Leading..., const JsonView&) const>;
  using text_function = std::move_only_function<Result<Json>(Leading..., Json) const>;

public:
  tool_handler() noexcept = default;
  tool_handler(std::nullptr_t) noexcept {}

  template <typename Handler>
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
    if (const auto* typed = std::get_if<node_function>(&function_)) {
      return (*typed)(leading..., json_node{arguments});
    }
    if (const auto* view = std::get_if<view_function>(&function_)) {
      return (*view)(leading..., arguments);
    }
    return std::get<text_function>(function_)(
        leading..., Json{.text = std::string{arguments.source()}});
  }

  // Templated on Text so braced `{"..."}` selects the Json overload unambiguously.
  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> operator()(Leading... leading,
                                        const Text& arguments) const {
    const std::string_view text{arguments};
    if (const auto* raw = std::get_if<text_function>(&function_)) {
      return (*raw)(leading..., Json{.text = std::string{text}});
    }
    return call_text_on_view(leading..., text);
  }

  [[nodiscard]] Result<Json> operator()(Leading... leading, Json arguments) const {
    if (const auto* raw = std::get_if<text_function>(&function_)) {
      return (*raw)(leading..., std::move(arguments));
    }
    return call_text_on_view(leading..., std::string_view{arguments.text});
  }

private:
  [[nodiscard]] Result<Json> call_text_on_view(Leading... leading,
                                               const std::string_view arguments) const {
    const auto call = [&](const auto& handler, const auto& parsed) -> Result<Json> {
      if (!parsed) {
        return argument_failure(
            invalid_json_error("tool arguments are not valid JSON", parsed.error()));
      }
      return handler(leading..., *parsed);
    };
    if (const auto* typed = std::get_if<node_function>(&function_)) {
      json_input input;
      return call(*typed, input.parse(arguments));
    }
    return call(std::get<view_function>(function_), json_node::parse(arguments));
  }

  std::variant<std::monostate, node_function, view_function, text_function> function_{};
};

// Trait instead of conditional_t so `const void&` is never formed.
template <typename Context> struct tool_function {
  using type = tool_handler<const Context&>;
};

template <> struct tool_function<void> {
  using type = tool_handler<>;
};

} // namespace scrydantic::detail
