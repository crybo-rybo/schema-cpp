#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/json_value.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace scrydantic::detail {

[[nodiscard]] inline std::string located(const std::string_view path,
                                         const std::string_view reason) {
  std::string text{path};
  text.push_back(' ');
  text.append(reason);
  return text;
}

// Path segments are pushed innermost-first on unwind and reversed only on error.
struct encode_failure {
  std::string reason{};
  std::vector<PathSegment> path{};
  bool whole{};
};

template <typename Type> using encode_result = std::expected<Type, encode_failure>;

[[nodiscard]] inline std::unexpected<encode_failure> encode_fail(std::string reason) {
  return std::unexpected(encode_failure{.reason = std::move(reason)});
}

[[nodiscard]] inline std::unexpected<encode_failure>
encode_fail_whole(std::string message) {
  return std::unexpected(encode_failure{.reason = std::move(message), .whole = true});
}

[[nodiscard]] inline encode_failure at_member(encode_failure failure,
                                              const std::string_view key) {
  failure.path.emplace_back(std::in_place_type<std::string>, key);
  return failure;
}

[[nodiscard]] inline encode_failure at_element(encode_failure failure,
                                               const std::size_t index) {
  failure.path.emplace_back(index);
  return failure;
}

[[nodiscard]] inline Error encode_failure_error(encode_failure failure) {
  if (failure.whole) {
    return Error{.message = std::move(failure.reason)};
  }
  std::ranges::reverse(failure.path);
  return Error{.message = located(json_path(failure.path), failure.reason)};
}

struct spelled_value {
  std::size_t depth{};
  JsonView value{};
};

struct decode_report {
  std::vector<Issue> issues{};
  // Host-only validator messages keyed by issue index when distinct from model_message.
  std::vector<std::pair<std::size_t, std::string>> host_reasons{};
  bool stopped{};
  DecodeOptions options{};
  std::optional<RecoveryHandler> on_recovery{};
  std::vector<spelled_value> spelled{};
  json::Value scalar{};
};

inline constexpr std::string_view unexplained_rejection = "is not valid";

// Non-empty enum avoids GCC 16 -O2 -Wmaybe-uninitialized on uninitialized empty error
// byte in std::expected.
enum class decode_failure : std::uint8_t {
  reported,
};

template <typename Type> using decode_result = std::expected<Type, decode_failure>;

// Uses std::unexpect: libstdc++ 16's converting std::expected ctor checks
// is_constructible<Type, unexpected>, recursing on std::optional<std::indirect<Self>>.
template <typename Type> [[nodiscard]] decode_result<Type> decode_failed() {
  return decode_result<Type>{std::unexpect, decode_failure::reported};
}

// Stack-linked path cursor; copies path segments only when an issue is reported.
class decode_cursor {
public:
  explicit decode_cursor(decode_report& report) noexcept : report_{&report} {}

  // Deleted rvalue overloads prevent dangling parent_ pointers; `key` must be static.
  [[nodiscard]] decode_cursor member(const std::string_view key) const& noexcept {
    return decode_cursor{report_, this, key, 0};
  }
  decode_cursor member(std::string_view key) const&& = delete;

  // `key` must outlive the decode; empty keys map to "" (non-null data()) to
  // distinguish keys from element indices.
  [[nodiscard]] decode_cursor entry(const std::string_view key) const& noexcept {
    return decode_cursor{report_, this, key.empty() ? std::string_view{""} : key, 0};
  }
  decode_cursor entry(std::string_view key) const&& = delete;

  [[nodiscard]] decode_cursor element(const std::size_t index) const& noexcept {
    return decode_cursor{report_, this, {}, index};
  }
  decode_cursor element(std::size_t index) const&& = delete;

  // Redirects issues to a trial report while preserving parent_ for depth().
  [[nodiscard]] decode_cursor with_report(decode_report& report) const& noexcept {
    return decode_cursor{&report, parent_, key_, index_};
  }
  decode_cursor with_report(decode_report& report) const&& = delete;

  // Mark only the issues added by checking this initializer. The original
  // kind and path still identify the underlying failure.
  template <typename Check> [[nodiscard]] bool check_default(Check check) const {
    if (!options().validate_defaults) {
      return true;
    }
    const auto start = report_->issues.size();
    if (check()) {
      return true;
    }
    for (std::size_t i = start; i < report_->issues.size(); ++i) {
      report_->issues[i].from_default = true;
    }
    return false;
  }

  [[nodiscard]] bool stopped() const noexcept { return report_->stopped; }

  // A rejected object inside a coerced string is still an input policy
  // violation. An enclosing default_on_error cannot hide it from the host.
  [[nodiscard]] bool propagate_invalid_json(decode_report& trial) const {
    const auto rejected =
        std::ranges::find(trial.issues, IssueKind::invalid_json, &Issue::kind);
    if (rejected == trial.issues.end()) {
      return false;
    }
    if (admit()) {
      report_->issues.push_back(std::move(*rejected));
    }
    return true;
  }

  [[nodiscard]] const DecodeOptions& options() const noexcept {
    return report_->options;
  }

  [[nodiscard]] std::optional<RecoveryHandler> on_recovery() const noexcept {
    return report_->on_recovery;
  }

  [[nodiscard]] std::size_t depth() const noexcept {
    std::size_t steps = 0;
    for (const decode_cursor* cursor = this; cursor->parent_ != nullptr;
         cursor = cursor->parent_) {
      ++steps;
    }
    return steps;
  }

  // A scalar has no children. Conversion and any constraints finish before
  // the next scalar is read, so just one slot suffices for the whole decode.
  [[nodiscard]] json::Value& scalar() const noexcept { return report_->scalar; }

  // Retains coerced JsonView per depth, pruning deeper entries from prior siblings.
  [[nodiscard]] const JsonView& keep(JsonView value) const {
    auto& kept = report_->spelled;
    const std::size_t level = depth();
    while (!kept.empty() && kept.back().depth >= level) {
      kept.pop_back();
    }
    return kept.emplace_back(level, std::move(value)).value;
  }

  void report(const IssueKind kind, const std::string_view reason,
              const std::optional<std::string_view> unknown_key = {}) const {
    if (admit()) {
      report_->issues.push_back(
          Issue{.kind = kind,
                .path = path(),
                .reason = std::string{reason},
                .unknown_key = std::optional<std::string>{unknown_key}});
    }
  }

  void reject(const Error& rejection) const {
    if (!admit()) {
      return;
    }
    const std::string_view model = rejection.model_message.empty()
                                       ? unexplained_rejection
                                       : std::string_view{rejection.model_message};
    const std::string_view host =
        rejection.message.empty() ? model : std::string_view{rejection.message};
    if (host != model) {
      report_->host_reasons.emplace_back(report_->issues.size(), host);
    }
    report_->issues.push_back(Issue{
        .kind = IssueKind::failed_check, .path = path(), .reason = std::string{model}});
  }

  [[nodiscard]] std::unexpected<decode_failure>
  fail(const IssueKind kind, const std::string_view reason) const {
    report(kind, reason);
    return std::unexpected(decode_failure::reported);
  }

private:
  decode_cursor(decode_report* const report, const decode_cursor* const parent,
                const std::string_view key, const std::size_t index) noexcept
      : report_{report}, parent_{parent}, key_{key}, index_{index} {}

  [[nodiscard]] bool admit() const noexcept {
    if (report_->issues.size() < max_issues) {
      return true;
    }
    report_->stopped = true;
    return false;
  }

  [[nodiscard]] std::vector<PathSegment> path() const {
    std::vector<PathSegment> segments{};
    for (const decode_cursor* cursor = this; cursor->parent_ != nullptr;
         cursor = cursor->parent_) {
      if (cursor->key_.data() != nullptr) {
        segments.emplace_back(std::in_place_type<std::string>, cursor->key_);
      } else {
        segments.emplace_back(cursor->index_);
      }
    }
    std::ranges::reverse(segments);
    return segments;
  }

  decode_report* report_{};
  const decode_cursor* parent_{};
  // Plain members instead of std::variant: GCC 16 fails to inline member() with a
  // variant (4% decode cost); key_.data() == nullptr marks an element index.
  std::string_view key_{};
  std::size_t index_{};
};

template <typename Reason>
[[nodiscard]] std::string issue_lines(const decode_report& report, Reason reason_of) {
  auto text = std::views::iota(0UZ, report.issues.size()) |
              std::views::transform([&](const std::size_t index) {
                const auto& issue = report.issues[index];
                auto path = json_path(issue.path);
                if (issue.from_default) {
                  path.insert(0, "default ");
                }
                return located(path, reason_of(index));
              }) |
              std::views::join_with('\n') | std::ranges::to<std::string>();
  if (report.stopped) {
    text.append("\nfurther issues past the first " + std::to_string(max_issues) +
                " were not reported");
  }
  return text;
}

[[nodiscard]] inline Error decode_error(decode_report report) {
  auto model_text =
      issue_lines(report, [&](const std::size_t index) -> std::string_view {
        return report.issues[index].reason;
      });
  auto host_text =
      report.host_reasons.empty()
          ? model_text
          : issue_lines(report, [&](const std::size_t index) -> std::string_view {
              const auto host =
                  std::ranges::find(report.host_reasons, index,
                                    &std::pair<std::size_t, std::string>::first);
              return host == report.host_reasons.end() ? report.issues[index].reason
                                                       : host->second;
            });
  // The client cannot fix an application default. In a mixed report keep
  // all issues for the host, without suggesting a retry to the model.
  if (std::ranges::any_of(report.issues, &Issue::from_default)) {
    model_text.clear();
  }
  return Error{
      .message = std::move(host_text),
      .model_message = std::move(model_text),
      .issues = std::move(report.issues),
      .truncated = report.stopped,
  };
}

// Built inline rather than via issue_lines(): modifying issue_lines() altered GCC 16
// TU-wide inlining into the encoder.
[[nodiscard]] inline Error invalid_result_error(const decode_report& report) {
  std::string message{};
  for (std::size_t index = 0; index < report.issues.size(); ++index) {
    const auto host = std::ranges::find(report.host_reasons, index,
                                        &std::pair<std::size_t, std::string>::first);
    message.append(index == 0 ? "result " : "\nresult ");
    message.append(located(json_path(report.issues[index].path),
                           host == report.host_reasons.end()
                               ? std::string_view{report.issues[index].reason}
                               : std::string_view{host->second}));
  }
  if (report.stopped) {
    message.append("\nfurther issues past the first " + std::to_string(max_issues) +
                   " were not reported");
  }
  return Error{.message = std::move(message),
               .stage = ErrorStage::result_validation,
               .truncated = report.stopped};
}

// A handler can itself run a decoder or another tool. Its error still
// belongs to the outer invocation stage, with all inner details intact.
[[nodiscard]] inline std::unexpected<Error> tool_failure(Error error,
                                                         ErrorStage stage) {
  error.stage = stage;
  return std::unexpected(std::move(error));
}

[[nodiscard]] inline std::unexpected<Error> argument_failure(Error error) {
  const auto stage = std::ranges::any_of(error.issues, &Issue::from_default)
                         ? ErrorStage::invalid_default
                         : ErrorStage::arguments;
  return tool_failure(std::move(error), stage);
}

[[nodiscard]] inline Error invalid_json_error(const std::string_view verdict,
                                              const json_parse_error& error) {
  const auto explained = [&error](const std::string_view what) {
    std::string text{what};
    text.append(": ");
    text.append(error.description);
    return text;
  };
  auto message = explained(verdict);
  return Error{
      .message = message,
      .model_message = std::move(message),
      .issues = {Issue{.kind = IssueKind::invalid_json,
                       .reason = explained("is not valid JSON")}},
      .location = error.location,
  };
}

} // namespace scrydantic::detail
