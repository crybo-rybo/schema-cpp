#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <utility>

static_assert(__cplusplus == 202302L, "the JSON consumer must build as C++23");
static_assert(noexcept(schemacpp::is_valid_utf8(std::string_view{})));
static_assert(schemacpp::is_valid_utf8("caf\xC3\xA9"));
static_assert(schemacpp::is_valid_utf8(std::string_view{"a\0\"b\n", 5}));
static_assert(!schemacpp::is_valid_utf8("\xC3"));

static_assert(noexcept(schemacpp::to_string(schemacpp::IssueKind::invalid_json)));
static_assert(schemacpp::to_string(schemacpp::IssueKind::conflicting_member) ==
              "conflicting_member");
static_assert(schemacpp::to_string(schemacpp::ErrorStage::result_encoding) ==
              "result_encoding");
static_assert(schemacpp::to_string(schemacpp::JsonErrorKind::duplicate_key) ==
              "duplicate_key");
static_assert(schemacpp::to_string(static_cast<schemacpp::IssueKind>(255)).empty());

namespace {

bool check_single_error_helpers() {
  constexpr std::string_view model_sv{"bad input"};
  const std::string model_str{"bad input"};
  const auto from_sv = schemacpp::rejection(model_sv);
  const auto from_lit = schemacpp::rejection("bad input");
  const auto from_str = schemacpp::rejection(model_str);
  const auto from_sv_empty = schemacpp::rejection(model_sv, {});
  const auto from_tool_sv = schemacpp::tool_error(model_sv);
  const auto from_fail_sv_only = schemacpp::fail(model_sv);
  return from_sv == from_lit && from_sv == from_str && from_sv == from_sv_empty &&
         from_sv == from_tool_sv && from_sv == from_fail_sv_only.error() &&
         from_sv.message == model_sv && from_sv.model_message == model_sv;
}

bool check_pair_error_helpers() {
  constexpr std::string_view model_sv{"bad input"};
  constexpr std::string_view host_sv{"internal detail"};
  const std::string model_str{"bad input"};
  const std::string host_str{"internal detail"};

  using RejectionFn = schemacpp::Error (*)(std::string, std::string);
  constexpr RejectionFn rejection_ptr = &schemacpp::rejection;

  const auto from_sv_host = schemacpp::rejection(model_sv, host_sv);
  const auto from_lit_sv = schemacpp::rejection("bad input", host_sv);
  const auto from_sv_lit = schemacpp::rejection(model_sv, "internal detail");
  const auto from_str_sv = schemacpp::tool_error(model_str, host_sv);
  const auto from_move = rejection_ptr(std::string{model_str}, std::string{host_str});
  const auto from_fail_sv = schemacpp::fail(model_sv, host_sv);
  const auto from_fail_lit = schemacpp::fail("bad input", "internal detail");
  const auto from_empty_host = schemacpp::fail({}, host_sv);
  return from_sv_host == from_lit_sv && from_sv_host == from_sv_lit &&
         from_sv_host == from_str_sv && from_sv_host == from_move &&
         from_sv_host == from_fail_sv.error() &&
         from_sv_host == from_fail_lit.error() &&
         from_sv_host != schemacpp::rejection(model_sv) &&
         from_empty_host.error().message == host_sv &&
         from_empty_host.error().model_message.empty();
}

} // namespace

int main() {
  constexpr std::string_view input{R"({"z":0,"a":42})"};
  if (!schemacpp::is_valid_utf8(input) || schemacpp::is_valid_utf8("\xED\xA0\x80")) {
    return 1;
  }
  const auto parsed = schemacpp::JsonView::parse(input);
  if (!parsed || parsed->to_json().text != R"({"a":42,"z":0})") {
    return 1;
  }

  const auto repeated =
      schemacpp::JsonView::parse(R"({"a":1,"a":2})", {.reject_duplicate_keys = true});
  if (repeated || !repeated.error().location.has_value() ||
      repeated.error().json_error != schemacpp::JsonErrorKind::duplicate_key) {
    return 1;
  }

  return check_single_error_helpers() && check_pair_error_helpers() ? 0 : 1;
}
