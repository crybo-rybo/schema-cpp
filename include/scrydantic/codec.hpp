#pragma once

#if !defined(__cpp_impl_reflection)
#error "Scrydantic requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/decode.hpp>
#include <scrydantic/detail/encode.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/schema.hpp>
#include <scrydantic/detail/validate.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/field_descriptor.hpp>
#include <scrydantic/json.hpp>
#include <string_view>
#include <type_traits>

/// Reflected P2996 JSON codec, validator, and JSON Schema generator.
namespace scrydantic {

/// Types supporting schema generation, encoding, and decoding.
template <typename Type>
concept SupportedValue =
    detail::value_problem(^^std::remove_cvref_t<Type>, detail::value_family::supported)
        .empty();

/// Types accepted by encode() and encode_verbatim() (includes std::string_view and
/// reference members).
template <typename Type>
concept Encodable =
    detail::value_problem(^^std::remove_cvref_t<Type>, detail::value_family::encodable)
        .empty();

/// Cv-unqualified object types produced by decode().
template <typename Type>
concept Decodable =
    !detail::is_qualified(^^Type) &&
    detail::value_problem(^^Type, detail::value_family::decodable).empty();

/// Complete plain aggregates accepted as reflected tool arguments.
template <typename Type>
concept ToolArguments = detail::tool_arguments_problem(^^Type).empty();

/// Canonical JSON Schema generated for any SupportedValue.
template <typename Value>
inline constexpr std::string_view schema_v = detail::checked_schema<Value>();

/// Canonical JSON Schema generated for a reflected ToolArguments aggregate.
template <typename Args>
inline constexpr std::string_view input_schema_v = detail::checked_input_schema<Args>();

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

/// Decodes a parsed JSON value into a reflected value, checking constraints and
/// validators.
template <typename Type>
[[nodiscard]] Result<Type> decode(const JsonView& view,
                                  const DecodeOptions& options = {}) {
  constexpr std::string_view problem = detail::decodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    // Use std::unexpect (see detail::decode_failed()) so rejected recursive types hit
    // only static_assert.
    return Result<Type>{std::unexpect};
  } else {
    return detail::decode<Type>(view, options);
  }
}

/// Parses JSON text and decodes it into a reflected value.
template <typename Type>
[[nodiscard]] Result<Type> decode(const std::string_view text,
                                  const DecodeOptions& options = {}) {
  // Monadic transform_error/and_then builds failures via std::unexpect (see
  // detail::decode_failed()) so rejected recursive types hit only static_assert.
  return JsonView::parse(text)
      .transform_error([text](const Error&) {
        return detail::invalid_json_error("JSON text is not valid JSON",
                                          detail::describe_invalid_json(text));
      })
      .and_then(
          [&options](const JsonView& view) { return decode<Type>(view, options); });
}

/// Parses `json.text` and decodes it into a reflected value.
template <typename Type>
[[nodiscard]] Result<Type> decode(const Json& json, const DecodeOptions& options = {}) {
  return decode<Type>(std::string_view{json.text}, options);
}

/// Checks constraints and validators on a program-built value (unlike decode(), checks
/// defaulted members too; skips `pattern`).
template <typename Type> [[nodiscard]] Status validate(const Type& value) {
  constexpr std::string_view problem = detail::encodable_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::validate<std::remove_cvref_t<Type>>(value);
  }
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
