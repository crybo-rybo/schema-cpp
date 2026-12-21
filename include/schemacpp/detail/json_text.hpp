#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <schemacpp/detail/json_utf.hpp>   // IWYU pragma: export
#include <schemacpp/detail/json_value.hpp> // IWYU pragma: export
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>

// Internal boundary across the compiled JSON core (not part of the stable API).
namespace schemacpp::detail {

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

inline constexpr json::Value null_json_value{};

// Borrowed handle to a parsed Value; avoids JsonView's two atomic ref-count ops per
// node. A pointer to a stack value is valid for the lifetime of that value.
// A document node needs a live owner. A default-constructed handle is empty.
class json_node {
public:
  json_node() noexcept = default;
  explicit json_node(const json::Value* value) noexcept : value_{value} {}

  [[nodiscard]] static std::expected<JsonView, json_parse_error>
  parse(std::string_view text);

  /// Check this subtree, with positions relative to the original document.
  [[nodiscard]] std::optional<json_parse_error> duplicate_error() const {
    return value_->duplicate_error();
  }

  // Default-constructed view or empty ref yields null.
  explicit json_node(const JsonView& view) noexcept
      : value_{view.value_ == nullptr ? &null_json_value
                                      : static_cast<const json::Value*>(view.value_)} {}

  explicit json_node(const JsonRef ref) noexcept
      : value_{ref.value_ == nullptr ? &null_json_value
                                     : static_cast<const json::Value*>(ref.value_)} {}

  [[nodiscard]] explicit operator bool() const noexcept { return value_ != nullptr; }

  [[nodiscard]] JsonKind kind() const noexcept { return value_->kind(); }
  [[nodiscard]] std::optional<bool> boolean() const noexcept {
    return value_->boolean();
  }
  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept {
    return value_->signed_integer();
  }
  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept {
    return value_->unsigned_integer();
  }
  [[nodiscard]] std::optional<double> number() const noexcept {
    return value_->number();
  }
  [[nodiscard]] std::optional<std::string_view> string() const noexcept {
    return value_->string();
  }
  [[nodiscard]] std::size_t size() const noexcept { return value_->size(); }
  [[nodiscard]] json_node find(const std::string_view name) const noexcept {
    return json_node{value_->find(name)};
  }
  [[nodiscard]] std::string_view source() const noexcept { return value_->source(); }
  [[nodiscard]] Json to_json() const;
  [[nodiscard]] json_validity append_canonical(std::string& output,
                                               std::size_t depth) const;

  [[nodiscard]] json::Array elements() const noexcept { return value_->elements(); }
  [[nodiscard]] json::Object members() const noexcept { return value_->members(); }

  [[nodiscard]] json_node at(const std::size_t index) const noexcept {
    return json_node{&value_->elements()[index]};
  }
  [[nodiscard]] std::string_view key_at(const std::size_t index) const noexcept {
    return value_->members()[index].key;
  }
  [[nodiscard]] json_node value_at(const std::size_t index) const noexcept {
    return json_node{&value_->members()[index].value};
  }

private:
  const json::Value* value_{};
};

namespace json {

struct Chunk;
struct ReleaseChunks {
  void operator()(Chunk* head) const noexcept;
};
using Chunks = std::unique_ptr<Chunk, ReleaseChunks>;

} // namespace json

// Scratch space for one synchronous parse. The node borrows both the
// input text and this nonmoving storage. It can never become a public JsonView.
class json_input {
public:
  // User-provided so value-initialization never zero-fills `local_`.
  json_input() noexcept {} // NOLINT(modernize-use-equals-default)
  json_input(const json_input&) = delete;
  json_input& operator=(const json_input&) = delete;

  [[nodiscard]] std::expected<json_node, json_parse_error>
  parse(std::string_view text) &;

private:
  json::Value root_{};
  json::Chunks chunks_{};
  alignas(std::max_align_t) std::array<char, 1024> local_;
};

// Add whitespace to canonical JSON produced by either writer.
void append_pretty_json(std::string& output, std::string_view text, std::size_t indent);
[[nodiscard]] Json pretty_json(Json compact, std::size_t indent);

// Canonical double format: positional for decimal exponents -4..15, else `1E-7`;
// non-finite writes null.
void append_canonical_json_number(std::string& output, double value);

// Shortest round-trip double matching std::to_chars(first, last, value);
// non-finite writes null.
void append_shortest_json_number(std::string& output, double value);

} // namespace schemacpp::detail
