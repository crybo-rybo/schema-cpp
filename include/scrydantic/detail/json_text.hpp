#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <scrydantic/detail/json_utf.hpp> // IWYU pragma: export
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>

// Internal boundary across the compiled JSON core (not part of the stable API).
namespace scrydantic::detail {

enum class json_validity : std::uint8_t {
  valid,
  too_deep,
  invalid,
};

// Single-pass validation under `depth` open containers; stops at first error.
[[nodiscard]] json_validity check_json(std::string_view input,
                                       std::size_t depth = 0) noexcept;

// Appends canonical JSON under `depth` open containers; returns `too_deep` if
// deduplicated nesting exceeds max_json_depth (leaves `output` unchanged on error).
[[nodiscard]] json_validity append_canonical_json(std::string& output,
                                                  std::string_view text,
                                                  std::size_t depth = 0);

// Appends `text` as a canonical JSON string; returns false (unchanged) if not UTF-8.
[[nodiscard]] bool append_utf8_json_string(std::string& output, std::string_view text);

// The caller adds its own message prefix and, for decoding, a root issue.
struct json_parse_error {
  std::string description{};
  JsonLocation location{};
};

// Borrowed handle to a parsed Value; avoids JsonView's two atomic ref-count ops per
// node. Valid while any JsonView into its Document lives; default-constructed is null.
class json_node {
public:
  json_node() noexcept = default;

  [[nodiscard]] static std::expected<JsonView, json_parse_error>
  parse(std::string_view text);

  /// Check this subtree, with positions relative to the original document.
  [[nodiscard]] std::optional<json_parse_error> duplicate_error() const;

  // Default-constructed view yields null.
  explicit json_node(const JsonView& view) noexcept;

  [[nodiscard]] explicit operator bool() const noexcept { return value_ != nullptr; }

  [[nodiscard]] JsonKind kind() const noexcept;
  [[nodiscard]] std::optional<bool> boolean() const noexcept;
  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept;
  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept;
  [[nodiscard]] std::optional<double> number() const noexcept;
  [[nodiscard]] std::optional<std::string_view> string() const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] json_node find(std::string_view name) const noexcept;
  [[nodiscard]] std::string_view source() const noexcept;
  [[nodiscard]] Json to_json() const;

  [[nodiscard]] json_node at(std::size_t index) const noexcept;
  [[nodiscard]] std::string_view key_at(std::size_t index) const noexcept;
  [[nodiscard]] json_node value_at(std::size_t index) const noexcept;

private:
  explicit json_node(const void* const value) noexcept : value_{value} {}

  const void* value_{};
};

// Canonical double format: positional for decimal exponents -4..15, else `1E-7`;
// non-finite writes null.
void append_canonical_json_number(std::string& output, double value);

} // namespace scrydantic::detail
