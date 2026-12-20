#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <scrydantic/detail/json_compact.hpp>
#include <scrydantic/error.hpp>
#include <string>
#include <string_view>

namespace scrydantic {

namespace detail {
class json_node;
} // namespace detail

/// Unvalidated serialized JSON boundary value (validated by consuming operations).
struct Json {
  std::string text{};
};

/// Optional checks after the JSON grammar has been accepted.
struct JsonParseOptions {
  /// Reject repeated decoded names within an object. Otherwise the last wins.
  bool reject_duplicate_keys{};
};

/// Kind of a JSON value observed through JsonView.
enum class JsonKind : std::uint8_t {
  /// JSON null, and the kind of a default-constructed JsonView.
  null,
  boolean,
  /// Negative whole number fitting int64_t.
  signed_integer,
  /// Non-negative whole number fitting uint64_t.
  unsigned_integer,
  /// Fractional, exponent, or `-0` numeric value.
  number,
  string,
  array,
  object,
};

/// Maximum array/object nesting depth accepted on parse or encode.
inline constexpr std::size_t max_json_depth = 256;

/// Read-only shared handle into a parsed immutable JSON document (object keys in
/// lexicographic order).
class JsonView final {
public:
  JsonView() = default;

  /// Parses JSON text; on failure returns an Error with 1-based line/code-point column
  /// and empty `issues` (see docs/guide.md for reason strings).
  [[nodiscard]] static Result<JsonView> parse(std::string_view text,
                                              JsonParseOptions options = {});

  /// Parses `json.text`, as parse(std::string_view) does.
  [[nodiscard]] static Result<JsonView> parse(const Json& json,
                                              JsonParseOptions options = {});

  [[nodiscard]] JsonKind kind() const noexcept;

  [[nodiscard]] std::optional<bool> boolean() const noexcept;

  /// Reads any negative or non-negative whole number fitting int64_t (unlike
  /// signed_integer()).
  [[nodiscard]] std::optional<std::int64_t> integer() const noexcept;

  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept;

  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept;

  [[nodiscard]] std::optional<double> number() const noexcept;

  [[nodiscard]] std::optional<std::string_view> string() const noexcept;

  [[nodiscard]] std::size_t size() const noexcept;

  [[nodiscard]] std::optional<JsonView> at(std::size_t index) const noexcept;

  [[nodiscard]] std::optional<std::string_view>
  key_at(std::size_t index) const noexcept;

  [[nodiscard]] std::optional<JsonView> value_at(std::size_t index) const noexcept;

  [[nodiscard]] std::optional<JsonView> find(std::string_view name) const noexcept;

  /// Nesting depth of canonicalized value (`encode_verbatim` may preserve deeper
  /// duplicates).
  [[nodiscard]] std::size_t depth() const noexcept;

  /// Original unformatted JSON slice from the parsed input (or `"null"` if empty).
  [[nodiscard]] std::string_view source() const noexcept;

  /// Serializes the viewed value as canonical JSON (sorted keys).
  [[nodiscard]] Json to_json() const;

private:
  friend class detail::json_node;

  explicit JsonView(std::shared_ptr<const void> value) noexcept;

  std::shared_ptr<const void> value_{};
};

/// Quotes and escapes UTF-8 text as a JSON string literal.
[[nodiscard]] std::string escape_json_string(std::string_view value);

/// Formats a double as canonical JSON (`null` for non-finite; differs from encode() on
/// whole doubles >= 2^53).
[[nodiscard]] std::string format_json_number(double value);

/// Checks in one allocation-free pass that `text` is one valid double-representable
/// JSON value within max_json_depth.
[[nodiscard]] bool is_valid_json(std::string_view text) noexcept;

/// Drops whitespace between JSON tokens while preserving keys, duplicates, escapes, and
/// numbers; returns empty if invalid.
[[nodiscard]] constexpr std::optional<std::string>
compact_json(const std::string_view text) {
  return detail::compact_json(text, max_json_depth);
}

} // namespace scrydantic
