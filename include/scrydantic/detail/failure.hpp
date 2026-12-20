#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/json_value.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <span>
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

// Writers share one error record and return a boolean on the hot path.
struct encode_sink {
  std::string& output;
  std::optional<encode_failure> failure{};

  [[nodiscard]] bool fail(std::string reason, const bool whole = false) {
    failure.emplace(encode_failure{.reason = std::move(reason), .whole = whole});
    return false;
  }

  [[nodiscard]] bool at_member(const std::string_view key) {
    if (!failure->whole) {
      failure->path.emplace_back(std::in_place_type<std::string>, key);
    }
    return false;
  }

  [[nodiscard]] bool at_element(const std::size_t index) {
    if (!failure->whole) {
      failure->path.emplace_back(index);
    }
    return false;
  }

  [[nodiscard]] Error error() && {
    if (failure->whole) {
      return Error{.message = std::move(failure->reason)};
    }
    std::ranges::reverse(failure->path);
    return Error{.message = located(json_path(failure->path), failure->reason)};
  }
};

struct spelled_value {
  std::size_t depth{};
  JsonView value{};
};

struct decode_report {
  std::vector<Issue> issues{};
  // Host-only validator messages keyed by issue index when distinct from model_message.
  std::vector<std::pair<std::size_t, std::string>> host_reasons{};
  // Start of the current default_on_error attempt, with its own issue cap.
  std::size_t first_issue{};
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

  enum class attempt : std::uint8_t { accepted, fallback, rejected };

  // The successful path only checkpoints the shared issue list. Nested
  // attempts restore their parent's limit before falling back.
  template <typename Read> [[nodiscard]] attempt try_member(Read read) const {
    const auto previous = std::exchange(report_->first_issue, report_->issues.size());
    const bool accepted = read();
    const auto first = std::exchange(report_->first_issue, previous);
    return accepted ? attempt::accepted : recover(first);
  }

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

  [[nodiscard]] const DecodeOptions& options() const noexcept {
    return report_->options;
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
    if (admit(kind)) {
      report_->issues.push_back(
          Issue{.kind = kind,
                .path = path(),
                .reason = std::string{reason},
                .unknown_key = std::optional<std::string>{unknown_key}});
    }
  }

  void reject(const Error& rejection) const {
    if (!admit(IssueKind::failed_check)) {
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

  [[nodiscard]] attempt recover(std::size_t first) const;

  [[nodiscard]] bool admit(const IssueKind kind) const noexcept {
    if (report_->issues.size() - report_->first_issue < max_issues) {
      return true;
    }
    report_->stopped = true;
    // Keep a rejected coerced structure until all enclosing default_on_error
    // attempts have seen it. Its rejection must survive a full issue list.
    return kind == IssueKind::invalid_json;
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
  // A strict rejection can occupy one temporary slot beyond the public cap.
  if (report.issues.size() > max_issues) {
    report.issues.resize(max_issues);
  }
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

[[gnu::cold]] inline decode_cursor::attempt
decode_cursor::recover(const std::size_t first) const {
  auto& report = *report_;
  const auto issues = std::span{report.issues}.subspan(first);
  auto& hosts = report.host_reasons;
  const auto reasons = std::ranges::lower_bound(
      hosts, first, {}, &std::pair<std::size_t, std::string>::first);
  const bool truncated = std::exchange(report.stopped, false);

  // An enclosing default cannot suppress a duplicate key in coerced input.
  std::optional<Issue> rejected;
  if (report.options.reject_duplicate_keys) {
    const auto found = std::ranges::find(issues, IssueKind::invalid_json, &Issue::kind);
    if (found != issues.end()) {
      rejected.emplace(std::move(*found));
    }
  }
  if (!rejected && report.on_recovery) {
    decode_report trial{.stopped = truncated};
    trial.issues.assign(std::make_move_iterator(issues.begin()),
                        std::make_move_iterator(issues.end()));
    for (auto it = reasons; it != hosts.end(); ++it) {
      trial.host_reasons.emplace_back(it->first - first, std::move(it->second));
    }
    (*report.on_recovery)(decode_error(std::move(trial)));
  }
  report.issues.resize(first);
  hosts.erase(reasons, hosts.end());
  if (rejected) {
    if (admit(rejected->kind)) {
      report.issues.push_back(std::move(*rejected));
    }
    return attempt::rejected;
  }
  return attempt::fallback;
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
