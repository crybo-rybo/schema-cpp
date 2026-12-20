#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <schemacpp/decode_options.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/json_value.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace schemacpp::detail {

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

// Independent spelling policies for typed floats and embedded Json values.
struct encode_spelling {
  bool canonical_numbers{};
  bool canonical_json{};
};

[[nodiscard]] inline bool is_path_identifier(const std::string_view key) noexcept {
  const auto starts_word = [](const char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || character == '_';
  };
  const auto continues_word = [&starts_word](const char character) {
    return starts_word(character) || (character >= '0' && character <= '9');
  };
  return !key.empty() && starts_word(key.front()) &&
         std::ranges::all_of(key, continues_word);
}

inline void append_json_path(std::string& text,
                             const std::span<const PathSegment> path) {
  text.push_back('$');
  for (const auto& segment : path) {
    if (const auto* key = std::get_if<std::string>(&segment)) {
      if (is_path_identifier(*key)) {
        text.push_back('.');
        text.append(*key);
      } else {
        text.push_back('[');
        append_json_string(text, *key);
        text.push_back(']');
      }
    } else {
      text.push_back('[');
      std::array<char, 24> buf;
      const auto end = std::to_chars(buf.data(), buf.data() + buf.size(),
                                     std::get<std::size_t>(segment));
      text.append(buf.data(), end.ptr);
      text.push_back(']');
    }
  }
}

// Writers share one error record and return a boolean on the hot path.
struct encode_sink {
  std::string& output;
  encode_spelling spelling{};
  std::optional<encode_failure> failure{};

  [[gnu::cold, gnu::noinline]] [[nodiscard]] bool fail(const std::string_view reason,
                                                       const bool whole = false) {
    failure.emplace(encode_failure{.reason = std::string{reason}, .whole = whole});
    return false;
  }

  [[gnu::cold, gnu::noinline]] [[nodiscard]] bool
  at_member(const std::string_view key) {
    if (!failure->whole) {
      failure->path.emplace_back(std::in_place_type<std::string>, key);
    }
    return false;
  }

  [[gnu::cold, gnu::noinline]] [[nodiscard]] bool at_element(const std::size_t index) {
    if (!failure->whole) {
      failure->path.emplace_back(index);
    }
    return false;
  }

  [[gnu::cold]] [[nodiscard]] Error error() && {
    if (failure->whole) {
      return Error{.message = std::move(failure->reason)};
    }
    std::ranges::reverse(failure->path);
    std::string message{};
    append_json_path(message, failure->path);
    message.push_back(' ');
    message.append(failure->reason);
    return Error{.message = std::move(message)};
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
  // Indices in `issues` of coerced duplicate-key rejections (never recovered).
  std::vector<std::size_t> duplicate_issues{};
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
  //
  // The tool stage and the model message depend on whether a default failed,
  // so a full report still keeps the first issue of a failed default. It sits
  // past the cap until decode_error trims the report, which keeps it in place
  // of a later input issue. A recovery attempt discards it with the rest.
  template <typename Check> [[nodiscard]] bool check_default(Check check) const {
    if (!options().validate_defaults) {
      return true;
    }
    auto& report = *report_;
    const auto start = report.issues.size();
    const bool full = start - report.first_issue >= max_issues;
    const auto window = full ? std::exchange(report.first_issue, start) : start;
    const bool passed = check();
    if (full) {
      report.first_issue = window;
    }
    if (passed) {
      return true;
    }
    if (full && report.issues.size() > start) {
      report.stopped = true;
      discard_from(start + 1);
    }
    for (std::size_t i = start; i < report.issues.size(); ++i) {
      report.issues[i].from_default = true;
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

  [[gnu::noinline]] void
  report(const IssueKind kind, const std::string_view reason,
         const std::optional<std::string_view> unknown_key = {}) const {
    if (admit(kind)) {
      report_->issues.push_back(
          Issue{.kind = kind,
                .path = path(),
                .reason = std::string{reason},
                .unknown_key = std::optional<std::string>{unknown_key}});
    }
  }

  void report_duplicate_key(const std::string_view reason) const {
    if (admit(IssueKind::invalid_json, true)) {
      report_->duplicate_issues.push_back(report_->issues.size());
      report_->issues.push_back(Issue{.kind = IssueKind::invalid_json,
                                      .path = path(),
                                      .reason = std::string{reason}});
    }
  }

  [[gnu::noinline]] void reject(const Error& rejection) const {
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

  [[gnu::cold]] [[nodiscard]] std::unexpected<decode_failure>
  fail(const IssueKind kind, const std::string_view reason) const {
    report(kind, reason);
    return std::unexpected(decode_failure::reported);
  }

private:
  decode_cursor(decode_report* const report, const decode_cursor* const parent,
                const std::string_view key, const std::size_t index) noexcept
      : report_{report}, parent_{parent}, key_{key}, index_{index} {}

  [[nodiscard]] attempt recover(std::size_t first) const;

  void discard_from(const std::size_t first) const {
    auto& hosts = report_->host_reasons;
    hosts.erase(std::ranges::lower_bound(hosts, first, {},
                                         &std::pair<std::size_t, std::string>::first),
                hosts.end());
    auto& duplicates = report_->duplicate_issues;
    duplicates.erase(std::ranges::lower_bound(duplicates, first), duplicates.end());
    report_->issues.resize(first);
  }

  [[nodiscard]] bool admit(const IssueKind kind,
                           const bool strict = false) const noexcept {
    if (report_->issues.size() - report_->first_issue < max_issues) {
      return true;
    }
    report_->stopped = true;
    // Strict failures must reach enclosing default_on_error attempts even
    // when the issue list is full.
    return strict ||
           (options().require_all_members && kind == IssueKind::missing_member);
  }

  [[gnu::noinline]] [[nodiscard]] std::vector<PathSegment> deep_path() const {
    const std::size_t n = depth();
    std::vector<PathSegment> segments{};
    segments.reserve(n);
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

  [[nodiscard]] std::vector<PathSegment> path() const {
    std::array<const decode_cursor*, 32> chain;
    std::size_t n = 0;
    const decode_cursor* cursor = this;
    for (; cursor->parent_ != nullptr && n < chain.size(); cursor = cursor->parent_) {
      chain[n++] = cursor;
    }
    if (cursor->parent_ != nullptr) [[unlikely]] {
      return deep_path();
    }
    std::vector<PathSegment> segments{};
    segments.reserve(n);
    for (std::size_t i = n; i > 0; --i) {
      const decode_cursor* const step = chain[i - 1];
      if (step->key_.data() != nullptr) {
        segments.emplace_back(std::in_place_type<std::string>, step->key_);
      } else {
        segments.emplace_back(step->index_);
      }
    }
    return segments;
  }

  decode_report* report_{};
  const decode_cursor* parent_{};
  // Plain members instead of std::variant: GCC 16 fails to inline member() with a
  // variant (4% decode cost); key_.data() == nullptr marks an element index.
  std::string_view key_{};
  std::size_t index_{};
};

enum class issue_text { model, host, result };

// Host reasons follow issue order, including after recovery. Merge the two
// lists as we write, keeping private reasons out of model responses.
[[nodiscard]] inline std::string issue_lines(const decode_report& report,
                                             const issue_text target) {
  std::string text{};
  text.reserve(report.issues.size() * 48U + (report.stopped ? 64U : 0U));
  auto host = report.host_reasons.begin();
  for (std::size_t index = 0; index < report.issues.size(); ++index) {
    if (index != 0) {
      text.push_back('\n');
    }
    const auto& issue = report.issues[index];
    if (target == issue_text::result) {
      text.append("result ");
    } else if (issue.from_default) {
      text.append("default ");
    }
    append_json_path(text, issue.path);
    text.push_back(' ');
    if (target != issue_text::model && host != report.host_reasons.end() &&
        host->first == index) {
      text.append(host->second);
      ++host;
    } else {
      text.append(issue.reason);
    }
  }
  if (report.stopped) {
    text.append("\nfurther issues past the first ");
    std::array<char, 24> buf;
    const auto end = std::to_chars(buf.data(), buf.data() + buf.size(), max_issues);
    text.append(buf.data(), end.ptr);
    text.append(" were not reported");
  }
  return text;
}

// A strict rejection or a failed default decides how a caller must respond,
// so either survives the cap in place of the latest ordinary issues. The
// others keep their order, and host reasons follow their issues.
inline void trim_issues(decode_report& report) {
  auto& issues = report.issues;
  if (issues.size() <= max_issues) {
    return;
  }
  report.stopped = true;
  const auto decisive = [&](const std::size_t index) {
    return issues[index].from_default ||
           std::ranges::binary_search(report.duplicate_issues, index);
  };
  std::size_t priority = 0;
  for (std::size_t index = 0; index < issues.size() && priority < max_issues; ++index) {
    if (decisive(index)) {
      ++priority;
    }
  }
  std::size_t ordinary = max_issues - priority;
  std::size_t kept_priority = priority;
  std::size_t kept = 0;
  auto host = report.host_reasons.begin();
  auto host_out = report.host_reasons.begin();
  for (std::size_t index = 0; index < issues.size(); ++index) {
    auto& slot = decisive(index) ? kept_priority : ordinary;
    const bool keep = slot != 0;
    if (keep) {
      --slot;
    }
    const bool has_host = host != report.host_reasons.end() && host->first == index;
    if (keep && has_host) {
      *host_out++ = {kept, std::move(host->second)};
    }
    if (has_host) {
      ++host;
    }
    if (keep) {
      if (kept != index) {
        issues[kept] = std::move(issues[index]);
      }
      ++kept;
    }
  }
  issues.resize(kept);
  report.host_reasons.erase(host_out, report.host_reasons.end());
}

[[nodiscard]] inline Error decode_error(decode_report report) {
  trim_issues(report);
  auto host_text = issue_lines(report, issue_text::host);
  // A client cannot fix an application default, even in a mixed report.
  std::string model_text{};
  if (!std::ranges::any_of(report.issues, &Issue::from_default)) {
    model_text = report.host_reasons.empty() ? host_text
                                             : issue_lines(report, issue_text::model);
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
  // A fallback for the enclosing value cannot supply missing wire members.
  if (report.options.require_all_members &&
      std::ranges::contains(issues, IssueKind::missing_member, &Issue::kind)) {
    if (report.issues.size() - report.first_issue > max_issues) {
      report.stopped = true;
    }
    return attempt::rejected;
  }
  auto& hosts = report.host_reasons;
  const auto reasons = std::ranges::lower_bound(
      hosts, first, {}, &std::pair<std::size_t, std::string>::first);
  const bool truncated = std::exchange(report.stopped, false);

  // An enclosing default cannot suppress a duplicate key in coerced input.
  auto& duplicates = report.duplicate_issues;
  const auto duplicate = std::ranges::lower_bound(duplicates, first);
  std::optional<Issue> rejected;
  if (duplicate != duplicates.end()) {
    rejected.emplace(std::move(report.issues[*duplicate]));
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
  duplicates.erase(duplicate, duplicates.end());
  if (rejected) {
    if (admit(rejected->kind, true)) {
      duplicates.push_back(report.issues.size());
      report.issues.push_back(std::move(*rejected));
    }
    return attempt::rejected;
  }
  return attempt::fallback;
}

[[nodiscard]] inline Error invalid_result_error(const decode_report& report) {
  return Error{.message = issue_lines(report, issue_text::result),
               .stage = ErrorStage::result_validation,
               .truncated = report.stopped};
}

// A handler can itself run a decoder or another tool. Its error still
// belongs to the outer invocation stage, with its issues and host message
// intact. Issues from a supplier or handler describe data the host chose, with
// paths and keys the caller never sent, so they never reach the model. A
// refusal built with fail() or tool_error() carries no issues and keeps its
// model message.
[[nodiscard]] inline std::unexpected<Error> tool_failure(Error error,
                                                         ErrorStage stage) {
  error.stage = stage;
  if ((stage == ErrorStage::supplier || stage == ErrorStage::handler) &&
      !error.issues.empty()) {
    error.model_message.clear();
  }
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
      .json_error = error.kind,
  };
}

} // namespace schemacpp::detail
