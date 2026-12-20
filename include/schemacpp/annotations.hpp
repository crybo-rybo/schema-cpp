#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <schemacpp/detail/json_utf.hpp>
#include <string_view>

/// P3394 annotation vocabulary for schemacpp's reflected codec and tools.
/// Class annotations go between the class-key and name; member/function annotations
/// precede the declaration. All annotations live in `inline namespace annotations`,
/// so callers may either qualify them as `schemacpp::...` or bring only the
/// annotations into scope with `using namespace schemacpp::annotations;`.
namespace schemacpp {

namespace detail {

// Owned structural string payload for text annotations.
template <std::size_t Size> struct fixed_text {
  static_assert(Size > 0);

  char text[Size]{};

  consteval fixed_text(const char (&value)[Size]) {
    for (std::size_t index = 0; index < Size; ++index) {
      text[index] = value[index];
    }
  }

  [[nodiscard]] constexpr std::string_view view() const noexcept {
    return {text, Size - 1};
  }

protected:
  // Copies Size - 1 characters; the null terminator stays zero.
  consteval explicit fixed_text(const std::string_view value) {
    for (std::size_t index = 0; index < value.size(); ++index) {
      text[index] = value[index];
    }
  }
};

// Integer types accepted as bounds (codec integers: excludes bool and character types).
template <typename Type>
concept bound_integer =
    std::integral<Type> && sizeof(Type) <= sizeof(std::uint64_t) &&
    !std::same_as<Type, bool> && !std::same_as<Type, char> &&
    !std::same_as<Type, signed char> && !std::same_as<Type, unsigned char> &&
    !std::same_as<Type, wchar_t> && !std::same_as<Type, char8_t> &&
    !std::same_as<Type, char16_t> && !std::same_as<Type, char32_t>;

template <typename Type>
concept bound_floating = std::same_as<Type, float> || std::same_as<Type, double>;

enum class bound_form : std::uint8_t {
  none,
  integer,
  floating,
};

// Structural range/multiple_of bound keeping exact integer sign/magnitude or double.
struct bound {
  bound_form form{};
  bool negative{};
  std::uint64_t magnitude{};
  double floating{};

  constexpr bound() noexcept = default;

  template <bound_integer Integer>
  // NOLINTNEXTLINE(google-explicit-constructor): a bound is written as a literal.
  consteval bound(const Integer value) noexcept : form{bound_form::integer} {
    if constexpr (std::signed_integral<Integer>) {
      negative = value < 0;
      // Unsigned negation avoids signed overflow on INT64_MIN.
      magnitude = negative ? std::uint64_t{0} - static_cast<std::uint64_t>(value)
                           : static_cast<std::uint64_t>(value);
    } else {
      magnitude = value;
    }
  }

  template <bound_floating Floating>
  // NOLINTNEXTLINE(google-explicit-constructor): a bound is written as a literal.
  consteval bound(const Floating value) noexcept
      : form{bound_form::floating}, floating{value} {}
};

// Deduce the scalar type while owning string bytes in the template argument.
template <typename Type> struct literal_value {
  static_assert(bound_integer<Type> || std::same_as<Type, bool>,
                "schemacpp::literal requires a string, integer or bool");
  Type data;
  consteval literal_value(Type value) : data{value} {}
};

template <std::size_t Size> struct literal_value<fixed_text<Size>> : fixed_text<Size> {
  using fixed_text<Size>::fixed_text;
};

template <std::size_t Size>
literal_value(const char (&)[Size]) -> literal_value<fixed_text<Size>>;

} // namespace detail

/// A stateless value whose JSON representation must equal the template argument.
template <detail::literal_value Constant> struct literal {
  static constexpr auto value = [] {
    if constexpr (requires { Constant.view(); }) {
      static_assert(detail::is_utf8(Constant.view()),
                    "schemacpp::literal requires UTF-8 text");
      return Constant.view();
    } else {
      return Constant.data;
    }
  }();
  constexpr bool operator==(const literal&) const = default;
};

inline namespace annotations {

template <std::size_t Size> struct description;

/// Builds a description annotation from a static-storage std::string_view.
template <const std::string_view& View> [[nodiscard]] consteval auto description_of();

/// Sets the JSON Schema `description` of a member, parameter, class, or scoped enum.
template <std::size_t Size> struct description : detail::fixed_text<Size> {
  using detail::fixed_text<Size>::fixed_text;

private:
  struct view_tag {};

  // Copies inside description<Size> so reflection and NTTP rules still see
  // description<Size>.
  consteval description(view_tag, const std::string_view value)
      : detail::fixed_text<Size>{value} {}

  template <const std::string_view& View> friend consteval auto description_of();
};

template <std::size_t Size> description(const char (&value)[Size]) -> description<Size>;

template <const std::string_view& View> [[nodiscard]] consteval auto description_of() {
  using annotation = description<View.size() + 1>;
  return annotation{typename annotation::view_tag{}, View};
}

/// Sets a schema title or a tool catalog title. It has no effect on validation.
template <std::size_t Size> struct title : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::title must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> title(const char (&value)[Size]) -> title<Size>;

/// Adds a custom JSON-valued schema keyword. Schema-only: not checked on encode/decode.
template <std::size_t KeySize, std::size_t ValueSize> struct keyword {
  detail::fixed_text<KeySize> key;
  detail::fixed_text<ValueSize> value;
};

template <std::size_t KeySize, std::size_t ValueSize>
keyword(const char (&key)[KeySize], const char (&value)[ValueSize])
    -> keyword<KeySize, ValueSize>;

/// Adds a custom string-valued schema keyword (schema-only; unchecked on
/// encode/decode).
template <std::size_t KeySize, std::size_t ValueSize> struct keyword_string {
  detail::fixed_text<KeySize> key;
  detail::fixed_text<ValueSize> value;
};

template <std::size_t KeySize, std::size_t ValueSize>
keyword_string(const char (&key)[KeySize], const char (&value)[ValueSize])
    -> keyword_string<KeySize, ValueSize>;

/// Sets the JSON Schema `format`. Schema-only: encoding and decoding do not check it.
template <std::size_t Size> struct format : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::format must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> format(const char (&value)[Size]) -> format<Size>;

struct deprecated_t {};

/// Marks a schema or tool catalog entry as deprecated. The value remains usable.
inline constexpr deprecated_t deprecated{};

/// Overrides the JSON key of a member, JSON string of an enumerator, or tool name.
template <std::size_t Size> struct name : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::name must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> name(const char (&value)[Size]) -> name<Size>;

/// Accepts a literal legacy key for one member or synthesized tool parameter.
/// Repeat for multiple spellings. Output and schemas use the canonical key.
template <std::size_t Size> struct alias : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::alias must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> alias(const char (&value)[Size]) -> alias<Size>;

/// Naming convention for schemacpp::rename_all (re-exported into schemacpp::).
enum class naming_rule : std::uint8_t {
  camel_case,
  pascal_case,
  kebab_case,
  screaming_snake_case,
};

using enum naming_rule;

/// Renames all declared members of a class or enumerators of a scoped enum.
struct rename_all {
  naming_rule rule;

  consteval explicit rename_all(const naming_rule chosen) noexcept : rule{chosen} {}
};

/// Discriminator value for an aggregate alternative in a tagged std::variant.
template <std::size_t Size> struct tag : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::tag must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> tag(const char (&value)[Size]) -> tag<Size>;

/// Discriminator key name for a tagged std::variant alternative (replaces `"type"`).
template <std::size_t Size> struct tag_key : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::tag_key must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> tag_key(const char (&value)[Size]) -> tag_key<Size>;

struct default_tag_t {};

/// Fallback tagged-variant alternative selected when the tag key is absent on decode.
inline constexpr default_tag_t default_tag{};

/// Marks a function as a model-callable tool with its description.
template <std::size_t Size> struct tool : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::tool needs a description for the model");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> tool(const char (&value)[Size]) -> tool<Size>;

struct skip_t {};

/// Omits a member with an initializer from the JSON contract and generated patches.
inline constexpr skip_t skip{};

struct skip_null_t {};

/// Omits disengaged std::optional members on encode and makes them optional on decode.
inline constexpr skip_null_t skip_null{};

struct emit_null_t {};

/// Restores `null` output for one std::optional member of a skip_null class.
inline constexpr emit_null_t emit_null{};

struct extra_t {};

/// Stores otherwise unknown object properties in a string-keyed map.
inline constexpr extra_t extra{};

struct ignore_unknown_t {};

/// Ignores unknown JSON object members on decode while keeping schemas closed.
inline constexpr ignore_unknown_t ignore_unknown{};

struct default_on_error_t {};

/// Keeps a member's default (or disengaged skip_null optional) when decoding it fails.
inline constexpr default_on_error_t default_on_error{};

struct flatten_t {};

/// Lifts an aggregate member's fields directly into the enclosing JSON object.
inline constexpr flatten_t flatten{};

struct transparent_t {};

/// Represents a single-member aggregate as its sole member directly in JSON and Schema.
inline constexpr transparent_t transparent{};

/// Numeric bounds for a member (JSON Schema `minimum`/`maximum`). Unchecked on encode.
struct range {
  detail::bound min{};
  detail::bound exclusive_min{};
  detail::bound max{};
  detail::bound exclusive_max{};
};

/// Numeric step constraint (`multipleOf`). Unchecked on encode.
struct multiple_of {
  detail::bound value{};
};

/// String length bounds in Unicode code points (`minLength`/`maxLength`). Unchecked on
/// encode.
struct length {
  std::size_t min{};
  std::size_t max{std::numeric_limits<std::size_t>::max()};
};

/// Element count bounds for vectors, inplace vectors and sets
/// (`minItems`/`maxItems`). Unchecked on encode.
struct items {
  std::size_t min{};
  std::size_t max{std::numeric_limits<std::size_t>::max()};
};

/// Entry count bounds for string-keyed maps (`minProperties`/`maxProperties`).
struct properties {
  std::size_t min{};
  std::size_t max{std::numeric_limits<std::size_t>::max()};
};

/// Sets a JSON Schema `pattern` regex on a std::string. Schema-only: not checked on
/// encode or decode.
template <std::size_t Size> struct pattern : detail::fixed_text<Size> {
  static_assert(Size > 1, "schemacpp::pattern must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

template <std::size_t Size> pattern(const char (&value)[Size]) -> pattern<Size>;

template <auto Normalizer> struct normalize_t {};

/// Mutates a supplied value during decoding, before its checks. The function
/// takes T& and returns void or Status. Omitted fields retain their defaults.
template <auto Normalizer> inline constexpr normalize_t<Normalizer> normalize{};

template <auto Validator> struct check_t {};

/// Attaches a validator function (`Status(const T&)`) checked on decode and validate(),
/// not on encode.
template <auto Validator> inline constexpr check_t<Validator> check{};

struct validator_t {};

/// Marks a public non-template member function returning Status as a class validator.
/// Must not be a template (e.g. `this const auto&`), as template annotations cannot be
/// read and are silently skipped with no diagnostic.
inline constexpr validator_t validator{};

} // namespace annotations

} // namespace schemacpp
