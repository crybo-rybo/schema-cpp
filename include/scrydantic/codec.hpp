#pragma once

#if !defined(__cpp_impl_reflection)
#error "Scrydantic requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <cstddef>
#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/decode.hpp>
#include <scrydantic/detail/encode.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/patch.hpp>
#include <scrydantic/detail/schema.hpp>
#include <scrydantic/detail/validate.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/field_descriptor.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

/// Reflected P2996 JSON codec, validator, and JSON Schema generator.
namespace scrydantic {

/// Specialize for a non-aggregate class with an owning supported wire_type,
/// static Result<Type> from_wire(wire_type) and static Result<wire_type>
/// to_wire(const Type&). Make the specialization visible before the first use.
template <typename Type> struct adapter;

/// Types supporting schema generation, encoding, and decoding.
template <typename Type>
concept SupportedValue =
    detail::value_problem_v<std::remove_cvref_t<Type>, detail::value_family::supported>.empty();

/// Types accepted by encode() and encode_verbatim() (includes std::string_view,
/// std::span and reference members).
template <typename Type>
concept Encodable =
    detail::value_problem_v<std::remove_cvref_t<Type>, detail::value_family::encodable>.empty();

/// Cv-unqualified object types produced by decode().
template <typename Type>
concept Decodable =
    !detail::is_qualified(^^Type) &&
    detail::value_problem_v<Type, detail::value_family::decodable>.empty();

/// Complete plain aggregates accepted as reflected tool arguments.
template <typename Type>
concept ToolArguments = detail::tool_arguments_problem(^^Type).empty();

/// The standard mode references only recursive objects. Compact mode also shares
/// repeated submodels in local $defs.
enum class SchemaMode { standard, compact };

/// Canonical JSON Schema generated for any SupportedValue.
template <typename Value, SchemaMode Mode = SchemaMode::standard>
inline constexpr std::string_view schema_v =
    detail::checked_schema<Value>(Mode == SchemaMode::compact);

/// Canonical JSON Schema generated for a reflected ToolArguments aggregate.
template <typename Args, SchemaMode Mode = SchemaMode::standard>
inline constexpr std::string_view input_schema_v =
    detail::checked_input_schema<Args>(Mode == SchemaMode::compact);

/// Encodes a reflected value as canonical JSON without checking constraints or
/// validators.
template <typename Type> [[nodiscard]] Result<Json> encode(const Type& value) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::encode_value<Type, detail::spelling::canonical>(value);
  }
}

/// Encodes canonical JSON with line breaks and indent spaces per level.
template <typename Type>
[[nodiscard]] Result<Json> encode_pretty(const Type& value,
                                         const std::size_t indent = 2) {
  return scrydantic::encode(value).transform([indent](Json&& compact) {
    return detail::pretty_json(std::move(compact), indent);
  });
}

/// Encodes a reflected value as JSON, keeping spliced `Json` payloads byte for byte.
template <typename Type> [[nodiscard]] Result<Json> encode_verbatim(const Type& value) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::encode_value<Type, detail::spelling::verbatim>(value);
  }
}

/// Appends canonical JSON without running validators. On failure the original
/// contents of `output` are restored. Clear it first to reuse its capacity.
template <typename Type>
[[nodiscard]] Status encode_into(const Type& value, std::string& output) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return detail::append_value<detail::spelling::canonical>(value, output);
  }
  return {};
}

/// Like encode_into(), preserving the original spelling of embedded `Json`.
template <typename Type>
[[nodiscard]] Status encode_verbatim_into(const Type& value, std::string& output) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return detail::append_value<detail::spelling::verbatim>(value, output);
  }
  return {};
}

namespace detail {

// Diagnose invalid targets before std::expected tries to store a reference.
template <typename Type> struct decode_target {
  static constexpr auto problem = decodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  using type = std::conditional_t<problem.empty(), Type, void>;
};

template <typename Type> using decoded_t = Result<typename decode_target<Type>::type>;

} // namespace detail

/// Decodes a parsed JSON value into a reflected value, checking constraints and
/// validators.
template <typename Type>
[[nodiscard]] detail::decoded_t<Type>
decode(const JsonView& view, const DecodeOptions& options = {},
       std::optional<RecoveryHandler> on_recovery = {}) {
  if constexpr (!detail::decode_target<Type>::problem.empty()) {
    return std::unexpected(Error{});
  } else {
    return detail::decode<Type>(detail::json_node{view}, options, on_recovery);
  }
}

/// Parses JSON text and decodes it into a reflected value.
template <typename Type>
[[nodiscard]] detail::decoded_t<Type>
decode(const std::string_view text, const DecodeOptions& options = {},
       std::optional<RecoveryHandler> on_recovery = {}) {
  if constexpr (!detail::decode_target<Type>::problem.empty()) {
    return std::unexpected(Error{});
  } else {
    detail::json_input input;
    const auto root = input.parse(text);
    if (!root) {
      return Result<Type>{
          std::unexpect,
          detail::invalid_json_error("JSON text is not valid JSON", root.error())};
    }
    return detail::decode<Type>(*root, options, on_recovery);
  }
}

/// Parses `json.text` and decodes it into a reflected value.
template <typename Type>
[[nodiscard]] detail::decoded_t<Type>
decode(const Json& json, const DecodeOptions& options = {},
       std::optional<RecoveryHandler> on_recovery = {}) {
  return decode<Type>(std::string_view{json.text}, options, on_recovery);
}

/// Checks constraints and validators on a complete value, including defaults.
template <typename Type> [[nodiscard]] Status validate(const Type& value) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::validate_root<std::remove_cvref_t<Type>>(value);
  }
}

/// Validates a complete value before writing canonical JSON.
template <typename Type> [[nodiscard]] Result<Json> encode_checked(const Type& value) {
  return scrydantic::validate(value).and_then(
      [&] { return scrydantic::encode(value); });
}

/// Validates a complete value before writing JSON with verbatim Json payloads.
template <typename Type>
[[nodiscard]] Result<Json> encode_verbatim_checked(const Type& value) {
  return scrydantic::validate(value).and_then(
      [&] { return scrydantic::encode_verbatim(value); });
}

/// An aggregate with one independently omittable replacement per JSON field.
template <typename Type> using patch_t = detail::patch_type<Type>;

/// Omits a patch field, leaving its target unchanged.
template <typename Type>
constexpr void omit_field(std::optional<Type>& field) noexcept {
  field.reset();
}

/// Supplies a replacement of the original member type.
template <typename Type>
constexpr void set_field(std::optional<Type>& field, std::type_identity_t<Type> value) {
  field.emplace(std::move(value));
}

/// Supplies an explicit null for an optional member.
template <typename Type>
constexpr void clear_field(std::optional<std::optional<Type>>& field) {
  field.emplace();
}

/// Supplies an explicit null for a variant with a null alternative.
template <typename... Types>
  requires(std::is_same_v<Types, std::monostate> || ...)
constexpr void clear_field(std::optional<std::variant<Types...>>& field) {
  field.emplace(std::in_place_type<std::monostate>);
}

/// Copies the fields that differ into a patch, expanding only flattened members.
template <typename Type>
[[nodiscard]] constexpr patch_t<Type> diff(const Type& before, const Type& after) {
  patch_t<Type> changes{};
  detail::copy_differences(before, after, changes);
  return changes;
}

/// Validation failures leave the model unchanged. Models without checks update
/// in place, so a throwing assignment can leave earlier changes applied.
template <typename Type>
[[nodiscard]] constexpr Status apply_patch(Type& value, const patch_t<Type>& changes) {
  return detail::apply_changes(value, changes);
}

/// Consumes supplied values, even if the updated model fails validation.
template <typename Type>
[[nodiscard]] constexpr Status apply_patch(Type& value, patch_t<Type>&& changes) {
  return detail::apply_changes(value, std::move(changes));
}

/// JSON keys of a reflected object type in lexical (encode) order, excluding variant
/// tags.
template <typename Type>
inline constexpr auto keys_v = detail::object_keys<std::remove_cvref_t<Type>>();

/// FieldDescriptors of a reflected object type in keys_v<Type> order.
template <typename Type>
inline constexpr auto fields_v = detail::object_fields<std::remove_cvref_t<Type>>();

/// Data member reflections behind each field in keys_v<Type> order.
template <typename Type>
inline constexpr auto field_members_v =
    detail::object_field_members<std::remove_cvref_t<Type>>();

/// Indices into keys_v/fields_v/field_members_v ordered by C++ declaration order.
template <typename Type>
inline constexpr auto declaration_order_v =
    detail::object_declaration_order<std::remove_cvref_t<Type>>();

namespace detail {

template <bool WithDescriptor> constexpr void visit_fields(auto& object, auto& visit) {
  using Plain = std::remove_cvref_t<decltype(object)>;
  template for (constexpr std::size_t index : declaration_order_v<Plain>) {
    constexpr auto field = field_layouts_v<Plain>[index];
    auto& owner = declaring_object<field.path, field.depth>(object);
    // Even reference and mutable members are read-only through a const owner.
    auto& value = std::forward_like<decltype(owner)>(owner.[:field.member:]);
    if constexpr (WithDescriptor) {
      visit(fields_v<Plain>[index], value);
    } else {
      visit(field.key_view(), value);
    }
  }
}

} // namespace detail

/// Visits each descriptor and its member by const reference in declaration order,
/// including disengaged optionals and fields of flattened objects.
template <typename Type, typename Visitor>
constexpr void for_each_field(const Type& object, Visitor&& visit) {
  detail::visit_fields<true>(std::as_const(object), visit);
}

/// Visits each JSON key and its member in declaration order without generating
/// field schemas.
template <typename Type, typename Visitor>
constexpr void for_each_key_value(const Type& object, Visitor&& visit) {
  detail::visit_fields<false>(object, visit);
}

/// A non-const lvalue grants writable access to its non-const members.
template <typename Type, typename Visitor>
constexpr void for_each_key_value(Type& object, Visitor&& visit) {
  detail::visit_fields<false>(object, visit);
}

/// Visits only supplied patch fields, with the final JSON key and a const
/// reference to the replacement (including an explicit null).
template <typename Patch, typename Visitor>
  requires(detail::kind_of(^^Patch) == detail::value_kind::aggregate &&
           detail::patch_model_of(^^Patch) != std::meta::info{})
constexpr void for_each_change(const Patch& changes, Visitor&& visit) {
  scrydantic::for_each_key_value(changes, [&](std::string_view key, const auto& field) {
    if (field) {
      visit(key, *field);
    }
  });
}

/// JSON names of a scoped enum's enumerators in declaration order.
template <typename Enum>
inline constexpr auto enumerators_v =
    detail::enumerator_json_names<std::remove_cvref_t<Enum>>();

/// Looks up the enumerator matching an exact JSON name, or returns std::nullopt.
template <typename Enum>
[[nodiscard]] constexpr std::optional<std::remove_cvref_t<Enum>>
enumerator_named(const std::string_view name) noexcept {
  using Plain = std::remove_cvref_t<Enum>;
  constexpr std::string_view problem = detail::enumerators_diagnostic<Plain>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::nullopt;
  } else {
    return detail::find_enumerator<Plain>(name);
  }
}

/// Returns an enumerator's JSON name (static storage), or empty if undeclared.
template <typename Enum>
[[nodiscard]] constexpr std::string_view enumerator_name(const Enum value) noexcept {
  using Plain = std::remove_cvref_t<Enum>;
  constexpr std::string_view problem = detail::enumerators_diagnostic<Plain>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::find_enumerator_name<Plain>(value);
  }
}

/// Tags of a tagged std::variant's alternatives in alternative order.
template <typename Variant>
inline constexpr auto tags_v = detail::variant_tags<std::remove_cvref_t<Variant>>();

} // namespace scrydantic
