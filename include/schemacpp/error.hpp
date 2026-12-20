#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace schemacpp {

/// Classification of a decode Issue.
enum class IssueKind : std::uint8_t {
  /// Rejected JSON input. The path identifies the root or a coerced string.
  invalid_json,
  wrong_type,
  out_of_range,
  /// Required member is absent (or a defaulted argument skipped before a later one).
  missing_member,
  unknown_member,
  unknown_enumerator,
  /// Tagged variant object lacks its tag key and no alternative carries default_tag.
  missing_tag,
  /// Tagged variant's tag key value matches no declared tag.
  unknown_tag,
  wrong_size,
  /// Value violates a literal or a numeric, length or size constraint.
  violated_constraint,
  /// Value rejected by a schemacpp::check or schemacpp::validator.
  failed_check,
  /// Multiple distinct input keys designate one member.
  conflicting_member,
};

/// Returns the canonical enumerator name of an IssueKind, or empty if undeclared.
[[nodiscard]] constexpr std::string_view to_string(const IssueKind kind) noexcept {
  switch (kind) {
  case IssueKind::invalid_json:
    return "invalid_json";
  case IssueKind::wrong_type:
    return "wrong_type";
  case IssueKind::out_of_range:
    return "out_of_range";
  case IssueKind::missing_member:
    return "missing_member";
  case IssueKind::unknown_member:
    return "unknown_member";
  case IssueKind::unknown_enumerator:
    return "unknown_enumerator";
  case IssueKind::missing_tag:
    return "missing_tag";
  case IssueKind::unknown_tag:
    return "unknown_tag";
  case IssueKind::wrong_size:
    return "wrong_size";
  case IssueKind::violated_constraint:
    return "violated_constraint";
  case IssueKind::failed_check:
    return "failed_check";
  case IssueKind::conflicting_member:
    return "conflicting_member";
  }
  return {};
}

/// Path step from root to an issue: object member key or zero-based array index.
using PathSegment = std::variant<std::string, std::size_t>;

/// Single decode or validation failure with location and reason.
struct Issue {
  IssueKind kind{};
  std::vector<PathSegment> path{};
  /// Sentence-tail reason (model-safe: schema/input words or validator model_message).
  std::string reason{};
  /// The program supplied this value through a model initializer.
  bool from_default{};
  /// Decoded key for unknown_member. The path still identifies its parent.
  std::optional<std::string> unknown_key{};

  [[nodiscard]] bool operator==(const Issue&) const = default;
};

/// Maximum issues reported by a single decode() or validate() call before stopping.
inline constexpr std::size_t max_issues = 64;

/// Formats a path as JSONPath rooted at `$` (e.g. `$.shapes[0].radius`).
[[nodiscard]] std::string json_path(std::span<const PathSegment> path);

/// RFC 6901 string form (empty for the root, without a URI fragment prefix).
[[nodiscard]] std::string json_pointer(std::span<const PathSegment> path);

/// Stage of a failed bound tool invocation, independent of any nested issues.
enum class ErrorStage : std::uint8_t {
  unspecified,
  unknown_tool,
  arguments,
  invalid_default,
  supplier,
  handler,
  result_validation,
  result_encoding,
};

/// Returns the canonical enumerator name of an ErrorStage, or empty if undeclared.
[[nodiscard]] constexpr std::string_view to_string(const ErrorStage stage) noexcept {
  switch (stage) {
  case ErrorStage::unspecified:
    return "unspecified";
  case ErrorStage::unknown_tool:
    return "unknown_tool";
  case ErrorStage::arguments:
    return "arguments";
  case ErrorStage::invalid_default:
    return "invalid_default";
  case ErrorStage::supplier:
    return "supplier";
  case ErrorStage::handler:
    return "handler";
  case ErrorStage::result_validation:
    return "result_validation";
  case ErrorStage::result_encoding:
    return "result_encoding";
  }
  return {};
}

/// Position in JSON input. The byte offset starts at zero. Lines and Unicode
/// code-point columns start at one, with LF starting a new line.
struct JsonLocation {
  std::size_t offset{};
  std::size_t line{};
  std::size_t column{};

  [[nodiscard]] bool operator==(const JsonLocation&) const = default;
};

/// Machine-readable classification of an input JSON parse or duplicate-key failure.
enum class JsonErrorKind : std::uint8_t {
  empty_input,
  unexpected_end_of_input,
  trailing_text,
  invalid_syntax,
  number_out_of_range,
  unterminated_string,
  control_character,
  invalid_escape,
  invalid_utf8,
  nesting_too_deep,
  duplicate_key,
};

/// Returns the canonical enumerator name of a JsonErrorKind, or empty if undeclared.
[[nodiscard]] constexpr std::string_view to_string(const JsonErrorKind kind) noexcept {
  switch (kind) {
  case JsonErrorKind::empty_input:
    return "empty_input";
  case JsonErrorKind::unexpected_end_of_input:
    return "unexpected_end_of_input";
  case JsonErrorKind::trailing_text:
    return "trailing_text";
  case JsonErrorKind::invalid_syntax:
    return "invalid_syntax";
  case JsonErrorKind::number_out_of_range:
    return "number_out_of_range";
  case JsonErrorKind::unterminated_string:
    return "unterminated_string";
  case JsonErrorKind::control_character:
    return "control_character";
  case JsonErrorKind::invalid_escape:
    return "invalid_escape";
  case JsonErrorKind::invalid_utf8:
    return "invalid_utf8";
  case JsonErrorKind::nesting_too_deep:
    return "nesting_too_deep";
  case JsonErrorKind::duplicate_key:
    return "duplicate_key";
  }
  return {};
}

/// Error value returned by fallible schemacpp operations.
struct Error {
  /// Host-side diagnostic (uses validator `message` for failed_check when non-empty).
  std::string message{};
  /// Model-safe diagnostic, or empty when nothing is actionable by a model.
  std::string model_message{};
  /// Issues collected (at most max_issues) for decode()/validate(); empty otherwise.
  std::vector<Issue> issues{};
  ErrorStage stage{};
  /// True only when the report discarded at least one further issue.
  bool truncated{};
  /// Present for input parser failures. End of input has offset text.size().
  std::optional<JsonLocation> location{};
  /// Present for input parser failures alongside `location`.
  std::optional<JsonErrorKind> json_error{};

  [[nodiscard]] bool operator==(const Error&) const = default;
};

namespace detail {

// Matches std::string_view (and view-convertible types) without competing with
// std::string, string literals, or braced `{}` on the std::string overloads.
template <typename Text>
concept string_view_only = std::convertible_to<Text, std::string_view> &&
                           !std::convertible_to<Text, std::string>;

} // namespace detail

/// Builds a validator rejection or tool refusal Error; empty host_message copies
/// model_message.
[[nodiscard]] inline Error rejection(std::string model_message,
                                     std::string host_message = {}) {
  // Copy model_message when host_message is empty so host logs still have the reason.
  if (host_message.empty()) {
    host_message = model_message;
  }
  return Error{
      .message = std::move(host_message),
      .model_message = std::move(model_message),
  };
}

template <detail::string_view_only Model>
[[nodiscard]] inline Error rejection(Model&& model_message,
                                     std::string host_message = {}) {
  return rejection(std::string{std::string_view{std::forward<Model>(model_message)}},
                   std::move(host_message));
}

template <detail::string_view_only Host>
[[nodiscard]] inline Error rejection(std::string model_message, Host&& host_message) {
  return rejection(std::move(model_message),
                   std::string{std::string_view{std::forward<Host>(host_message)}});
}

template <detail::string_view_only Model, detail::string_view_only Host>
[[nodiscard]] inline Error rejection(Model&& model_message, Host&& host_message) {
  return rejection(std::string{std::string_view{std::forward<Model>(model_message)}},
                   std::string{std::string_view{std::forward<Host>(host_message)}});
}

/// Alias for rejection() intended for tool handlers refusing a call.
[[nodiscard]] inline Error tool_error(std::string model_message,
                                      std::string host_message = {}) {
  return rejection(std::move(model_message), std::move(host_message));
}

template <detail::string_view_only Model>
[[nodiscard]] inline Error tool_error(Model&& model_message,
                                      std::string host_message = {}) {
  return rejection(std::forward<Model>(model_message), std::move(host_message));
}

template <detail::string_view_only Host>
[[nodiscard]] inline Error tool_error(std::string model_message, Host&& host_message) {
  return rejection(std::move(model_message), std::forward<Host>(host_message));
}

template <detail::string_view_only Model, detail::string_view_only Host>
[[nodiscard]] inline Error tool_error(Model&& model_message, Host&& host_message) {
  return rejection(std::forward<Model>(model_message),
                   std::forward<Host>(host_message));
}

/// Builds a `std::unexpected<Error>` wrapping rejection(model_message, host_message).
[[nodiscard]] inline std::unexpected<Error> fail(std::string model_message,
                                                 std::string host_message = {}) {
  return std::unexpected<Error>{
      rejection(std::move(model_message), std::move(host_message))};
}

template <detail::string_view_only Model>
[[nodiscard]] inline std::unexpected<Error> fail(Model&& model_message,
                                                 std::string host_message = {}) {
  return std::unexpected<Error>{
      rejection(std::forward<Model>(model_message), std::move(host_message))};
}

template <detail::string_view_only Host>
[[nodiscard]] inline std::unexpected<Error> fail(std::string model_message,
                                                 Host&& host_message) {
  return std::unexpected<Error>{
      rejection(std::move(model_message), std::forward<Host>(host_message))};
}

template <detail::string_view_only Model, detail::string_view_only Host>
[[nodiscard]] inline std::unexpected<Error> fail(Model&& model_message,
                                                 Host&& host_message) {
  return std::unexpected<Error>{
      rejection(std::forward<Model>(model_message), std::forward<Host>(host_message))};
}

/// Builds the model-facing Error for an unknown tool call, listing `known` tool names.
[[nodiscard]] Error unknown_tool_error(std::string_view name,
                                       std::span<const std::string_view> known);

template <typename T> using Result = std::expected<T, Error>;

using Status = Result<void>;

} // namespace schemacpp
