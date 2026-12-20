#include <limits>
// Compare operations on the same declarations. Keep their intentional
// differences visible even as the defaults and encoding options evolve.
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <variant>

namespace {

using scrydantic::IssueKind;
using scrydantic::JsonView;

scrydantic::Status available(const std::string& name) {
  if (name == "taken") {
    return scrydantic::fail("is unavailable", "conflicts with record 42");
  }
  return {};
}

struct Limits {
  [[= scrydantic::range{.min = 1}]] int count{1};
  [[= scrydantic::skip_null]] std::optional<std::string> note;
  bool operator==(const Limits&) const = default;
};

struct Account {
  [[= scrydantic::check<&available>]] std::string name;
  std::optional<int> quota;
  [[= scrydantic::flatten]] Limits limits;
  [[= scrydantic::default_on_error]] int retries{2};
  bool operator==(const Account&) const = default;
};

struct BadDefault {
  [[= scrydantic::range{.min = 1}]] int count{};
};

template <typename Model> auto echo(int& calls) {
  return scrydantic::bind_handler<Model>([&calls](Model model) {
    ++calls;
    return model;
  });
}

void check_issue(const scrydantic::Error& error, IssueKind kind,
                 std::string_view path) {
  REQUIRE(error.issues.size() == 1);
  CHECK(error.issues.front().kind == kind);
  CHECK(scrydantic::json_path(error.issues.front().path) == path);
  if (kind == IssueKind::failed_check) {
    CHECK(error.message == "$.name conflicts with record 42");
    CHECK(error.model_message == "$.name is unavailable");
    CHECK(error.issues.front().reason == "is unavailable");
  } else {
    CHECK(error.message == error.model_message);
  }
}

TEST_CASE("Account schema and round trips agree on required and defaulted fields",
          "[contract]") {
  CHECK(scrydantic::schema_v<Account> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("count":{"default":1,"minimum":1,"type":"integer"},)"
        R"("name":{"type":"string"},)"
        R"("note":{"anyOf":[{"type":"string"},{"type":"null"}]},)"
        R"("quota":{"anyOf":[{"type":"integer"},{"type":"null"}]},)"
        R"("retries":{"default":2,"type":"integer"}},)"
        R"("required":["name","quota"],"type":"object"})");

  const std::string_view defaults =
      R"({"count":1,"name":"a","quota":null,"retries":2})";
  struct Example {
    std::string_view input;
    std::string_view output;
    int recoveries;
  };
  for (const auto& row : {
           Example{R"({"name":"a","quota":null})", defaults, 0},
           Example{R"({"name":"a","quota":null,"note":null,"retries":"oops"})",
                   defaults, 1},
           Example{R"({"name":"a","quota":3,"note":"ok","count":5,"retries":0})",
                   R"({"count":5,"name":"a","note":"ok","quota":3,"retries":0})", 0},
       }) {
    CAPTURE(row.input);
    int recovered = 0;
    const auto recover = [&](const scrydantic::Error& error) {
      ++recovered;
      check_issue(error, IssueKind::wrong_type, "$.retries");
    };
    const auto view = JsonView::parse(row.input);
    REQUIRE(view);
    const auto text = scrydantic::decode<Account>(row.input, {}, recover);
    const auto parsed = scrydantic::decode<Account>(*view, {}, recover);
    REQUIRE(text);
    REQUIRE(parsed);
    CHECK(*text == *parsed);
    CHECK(recovered == 2 * row.recoveries);
    CHECK(scrydantic::validate(*text));
    const auto json = scrydantic::encode(*text);
    REQUIRE(json);
    CHECK(json->text == row.output);
    const auto again = scrydantic::decode<Account>(*json);
    REQUIRE(again);
    CHECK(*again == *text);

    int calls = 0;
    const auto handler = echo<Account>(calls);
    const auto result = handler(*view);
    REQUIRE(result);
    CHECK(result->text == row.output);
    CHECK(calls == 1);
  }
}

TEST_CASE("Account input errors match across text, view and bound echo", "[contract]") {
  struct Example {
    std::string_view input;
    IssueKind kind;
    std::string_view path;
  };
  for (const auto& row : {
           Example{R"({"name":"a"})", IssueKind::missing_member, "$.quota"},
           Example{R"({"quota":null})", IssueKind::missing_member, "$.name"},
           Example{R"({"name":"a","quota":null,"count":null})", IssueKind::wrong_type,
                   "$.count"},
           Example{R"({"name":"a","quota":null,"count":0})",
                   IssueKind::violated_constraint, "$.count"},
           Example{R"({"name":"taken","quota":1})", IssueKind::failed_check, "$.name"},
       }) {
    CAPTURE(row.input);
    const auto view = JsonView::parse(row.input);
    REQUIRE(view);
    const auto text = scrydantic::decode<Account>(row.input);
    const auto parsed = scrydantic::decode<Account>(*view);
    REQUIRE_FALSE(text);
    REQUIRE_FALSE(parsed);
    check_issue(text.error(), row.kind, row.path);
    CHECK(text.error().issues == parsed.error().issues);
    int calls = 0;
    const auto handler = echo<Account>(calls);
    const auto result = handler(row.input);
    REQUIRE_FALSE(result);
    check_issue(result.error(), row.kind, row.path);
    CHECK(calls == 0);
  }
}

TEST_CASE("Account patches omit required keys and validate replacements",
          "[contract]") {
  using Patch = scrydantic::patch_t<Account>;
  CHECK(scrydantic::schema_v<Patch>.contains(R"("required":[])"));
  Account account{.name = "a", .quota = 5, .limits = {}};
  const auto changes = scrydantic::decode<Patch>(R"({"quota":null,"count":2})");
  REQUIRE(changes);
  const auto json = scrydantic::encode(*changes);
  REQUIRE(json);
  CHECK(json->text == R"({"count":2,"quota":null})");
  REQUIRE(scrydantic::apply_patch(account, *changes));
  CHECK(account ==
        Account{.name = "a", .quota = {}, .limits = {.count = 2, .note = {}}});
  const auto rejected = scrydantic::decode<Patch>(R"({"name":"taken"})");
  REQUIRE_FALSE(rejected);
  check_issue(rejected.error(), IssueKind::failed_check, "$.name");
  Patch edited{};
  edited.name = "taken";
  const auto status = scrydantic::apply_patch(account, edited);
  REQUIRE_FALSE(status);
  check_issue(status.error(), IssueKind::failed_check, "$.name");
  CHECK(account.name == "a");
}

TEST_CASE("BadDefault is trusted on omission but checked as a value or tool result",
          "[contract]") {
  CHECK(scrydantic::schema_v<BadDefault>.contains(R"("default":0,"minimum":1)"));
  const auto view = JsonView::parse("{}");
  REQUIRE(view);
  const auto from_text = scrydantic::decode<BadDefault>("{}");
  const auto from_view = scrydantic::decode<BadDefault>(*view);
  REQUIRE(from_text);
  REQUIRE(from_view);
  CHECK(from_text->count == 0);
  CHECK(from_view->count == 0);
  const auto status = scrydantic::validate(*from_text);
  REQUIRE_FALSE(status);
  check_issue(status.error(), IssueKind::violated_constraint, "$.count");
  const auto json = scrydantic::encode(*from_text);
  REQUIRE(json);
  CHECK(json->text == R"({"count":0})");
  const auto supplied = scrydantic::decode<BadDefault>(*json);
  REQUIRE_FALSE(supplied);
  CHECK(supplied.error().issues == status.error().issues);

  int calls = 0;
  const auto handler = echo<BadDefault>(calls);
  const auto failed = handler(*view);
  REQUIRE_FALSE(failed);
  CHECK(calls == 1);
  CHECK(failed.error().message == "result $.count must be at least 1");
  CHECK(failed.error().model_message.empty());
  CHECK(failed.error().issues.empty());
  CHECK_FALSE(handler(*json));
  CHECK(calls == 1);
}

TEST_CASE("Schema hints, number spelling and raw payloads have distinct contracts",
          "[contract]") {
  struct Message {
    [[ = scrydantic::pattern{"^[A-Z]+$"},
       = scrydantic::format{"email"} ]] std::string label;
    std::variant<int, double> n;
    scrydantic::Json raw;
  };
  // Schema-only keywords never run as validators. Numeric alternatives are
  // selected from the JSON spelling, even when a double started as 2.0.
  CHECK(scrydantic::schema_v<Message>.contains(R"("pattern":"^[A-Z]+$")"));
  CHECK(scrydantic::schema_v<Message>.contains(R"("format":"email")"));
  const auto input =
      scrydantic::decode<Message>(R"({"label":"?","n":2.0,"raw":[ 1.0 ]})");
  REQUIRE(input);
  CHECK(scrydantic::validate(*input));
  CHECK(std::holds_alternative<double>(input->n));
  const auto canonical = scrydantic::encode(*input);
  const auto verbatim = scrydantic::encode_verbatim(*input);
  REQUIRE(canonical);
  REQUIRE(verbatim);
  CHECK(canonical->text == R"({"label":"?","n":2,"raw":[1]})");
  CHECK(verbatim->text == R"({"label":"?","n":2,"raw":[ 1.0 ]})");
  const auto again = scrydantic::decode<Message>(*verbatim);
  REQUIRE(again);
  CHECK(std::holds_alternative<int>(again->n));
  CHECK(again->raw.text == input->raw.text);
}
constexpr scrydantic::DecodeOptions check_defaults{.validate_defaults = true};

TEST_CASE("BadDefault can stop decoding and bound handlers at the initializer",
          "[contract]") {
  const auto view = JsonView::parse("{}");
  REQUIRE(view);
  int calls = 0;
  const auto handler = scrydantic::bind_handler<BadDefault>(
      [&calls](BadDefault value) {
        ++calls;
        return value.count;
      },
      check_defaults);
  const auto expect_bad_default = [](const auto& result) {
    REQUIRE_FALSE(result);
    const auto& error = result.error();
    REQUIRE(error.issues.size() == 1);
    CHECK(error.issues[0].from_default);
    CHECK(error.issues[0].kind == IssueKind::violated_constraint);
    CHECK(scrydantic::json_path(error.issues[0].path) == "$.count");
    CHECK(error.message == "default $.count must be at least 1");
    CHECK(error.model_message.empty());
  };
  expect_bad_default(scrydantic::decode<BadDefault>("{}", check_defaults));
  expect_bad_default(scrydantic::decode<BadDefault>(*view, check_defaults));
  expect_bad_default(handler("{}"));
  expect_bad_default(handler(*view));
  const auto supplied = handler(R"({"count":0})");
  REQUIRE_FALSE(supplied);
  REQUIRE(supplied.error().issues.size() == 1);
  CHECK_FALSE(supplied.error().issues[0].from_default);
  CHECK(supplied.error().model_message == "$.count must be at least 1");
  CHECK(calls == 0);
  CHECK(handler(R"({"count":1})"));
  CHECK(calls == 1);
}

struct RecoveredDefault {
  [[ = scrydantic::default_on_error, = scrydantic::range{.min = 1} ]] int zcount{};
};

// Unknown keys that sort before every declared key fill the report first.
std::string with_unknown_keys(const std::size_t count, const std::string_view tail) {
  std::string input{"{"};
  for (std::size_t i = 0; i < count; ++i) {
    input += "\"a" + std::to_string(100 + i) + "\":0,";
  }
  input += tail;
  input += "}";
  return input;
}

TEST_CASE("a failed default keeps its provenance in a full issue report",
          "[contract]") {
  const auto expect = [](const auto& result, const std::size_t preceding,
                         const std::string_view path) {
    CAPTURE(preceding);
    REQUIRE_FALSE(result);
    const auto& error = result.error();
    const bool full = preceding + 1 > scrydantic::max_issues;
    CHECK(error.issues.size() == (full ? scrydantic::max_issues : preceding + 1));
    CHECK(error.truncated == full);
    CHECK(error.model_message.empty());
    REQUIRE_FALSE(error.issues.empty());
    const auto& last = error.issues.back();
    CHECK(last.from_default);
    CHECK(scrydantic::json_path(last.path) == path);
    CHECK(std::ranges::count_if(error.issues, &scrydantic::Issue::from_default) == 1);
    CHECK(error.message.contains("default " + std::string{path}));
  };
  int calls = 0;
  const auto omitted = scrydantic::bind_handler<BadDefault>(
      [&calls](BadDefault) { return ++calls; }, check_defaults);
  const auto recovered = scrydantic::bind_handler<RecoveredDefault>(
      [&calls](RecoveredDefault) { return ++calls; }, check_defaults);
  for (const std::size_t preceding : {std::size_t{63}, std::size_t{64}}) {
    const auto missing = with_unknown_keys(preceding, "");
    const auto omitted_input = missing.substr(0, missing.size() - 2) + "}";
    expect(scrydantic::decode<BadDefault>(omitted_input, check_defaults), preceding,
           "$.count");
    const auto tool = omitted(omitted_input);
    expect(tool, preceding, "$.count");
    CHECK(tool.error().stage == scrydantic::ErrorStage::invalid_default);

    const auto bad = with_unknown_keys(preceding, R"("zcount":"x")");
    expect(scrydantic::decode<RecoveredDefault>(bad, check_defaults), preceding,
           "$.zcount");
    const auto recovered_tool = recovered(bad);
    expect(recovered_tool, preceding, "$.zcount");
    CHECK(recovered_tool.error().stage == scrydantic::ErrorStage::invalid_default);
  }
  CHECK(calls == 0);

  // A report that overflows stops decoding before any default is read.
  const auto stopped = with_unknown_keys(70, "");
  const auto early = omitted(stopped.substr(0, stopped.size() - 2) + "}");
  REQUIRE_FALSE(early);
  CHECK(early.error().stage == scrydantic::ErrorStage::arguments);
  CHECK(early.error().truncated);
  CHECK_FALSE(std::ranges::any_of(early.error().issues, &scrydantic::Issue::from_default));

  // Without the failed default, a full report of input issues stays model-safe.
  const auto ordinary =
      scrydantic::decode<RecoveredDefault>(with_unknown_keys(70, R"("zcount":2)"));
  REQUIRE_FALSE(ordinary);
  CHECK(ordinary.error().issues.size() == scrydantic::max_issues);
  CHECK(ordinary.error().truncated);
  CHECK_FALSE(ordinary.error().model_message.empty());
}

TEST_CASE("a strict duplicate past a full issue report stays visible", "[contract]") {
  struct Nested {
    std::map<std::string, int> zvalues;
  };
  const auto input = with_unknown_keys(64, R"("zvalues":"{\"k\":1,\"k\":2}")");
  const auto decoded = scrydantic::decode<Nested>(
      input, {.coerce_structures = true, .reject_duplicate_keys = true});
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues.size() == scrydantic::max_issues);
  CHECK(decoded.error().truncated);
  CHECK(decoded.error().issues.back().kind == IssueKind::invalid_json);
  CHECK(scrydantic::json_path(decoded.error().issues.back().path) == "$.zvalues");
}

struct Counters {
  int member{};
  int inner{};
  int outer{};
};
Counters checks{};
int initial{};
int count_from_environment() { return initial; }
scrydantic::Status positive(const int& value) {
  ++checks.member;
  if (value <= 0) {
    return scrydantic::fail("must be positive", "environment setting is invalid");
  }
  return {};
}

struct Policy {
  [[ = scrydantic::default_on_error, = scrydantic::check<&positive> ]] int count{
      count_from_environment()};
  [[ = scrydantic::skip_null, = scrydantic::check<&positive> ]] std::optional<int>
      skipped{-1};
  [[= scrydantic::validator]] scrydantic::Status valid() const {
    ++checks.inner;
    return {};
  }
};

struct Request {
  Policy nested{};
  [[= scrydantic::flatten]] Policy flat;
  [[= scrydantic::validator]] scrydantic::Status valid() const {
    ++checks.outer;
    return {};
  }
};

TEST_CASE("Used defaults and supplied replacements each run checks once",
          "[contract]") {
  initial = 3;
  for (const auto text :
       {"{}", R"({"nested":{},"skipped":null})", R"({"nested":{"count":1},"count":2})",
        R"({"nested":{},"count":"bad"})"}) {
    CAPTURE(text);
    checks = {};
    const auto result = scrydantic::decode<Request>(text, check_defaults);
    // An omitted nested object is validated as initialized, including its
    // explicitly initialized optional. A decoded skip_null field is cleared.
    if (std::string_view{text} == "{}") {
      REQUIRE_FALSE(result);
      CHECK(result.error().message ==
            "default $.nested.skipped environment setting is invalid");
      CHECK(result.error().model_message.empty());
      continue;
    }
    REQUIRE(result);
    CHECK_FALSE(result->flat.skipped);
    CHECK(checks.member == 2);
    CHECK(checks.inner == 2);
    CHECK(checks.outer == 1);
  }
}

TEST_CASE("A failed recovery keeps client issues separate from invalid defaults",
          "[contract]") {
  initial = 0;
  checks = {};
  int notices = 0;
  const auto notify = [&](const scrydantic::Error& error) {
    ++notices;
    check_issue(error, IssueKind::wrong_type, "$.count");
    CHECK_FALSE(error.issues.front().from_default);
  };
  const auto result = scrydantic::decode<Request>(
      R"({"nested":{"count":1},"count":"bad","extra":false})", check_defaults, notify);
  REQUIRE_FALSE(result);
  CHECK(notices == 1);
  const auto& error = result.error();
  REQUIRE(error.issues.size() == 2);
  CHECK(error.issues[0].kind == IssueKind::unknown_member);
  CHECK_FALSE(error.issues[0].from_default);
  CHECK(error.issues[1].kind == IssueKind::failed_check);
  CHECK(error.issues[1].from_default);
  CHECK(error.issues[1].reason == "must be positive");
  CHECK(error.message.ends_with("default $.count environment setting is invalid"));
  CHECK(error.model_message.empty());
  CHECK(checks.member == 2);
  CHECK(checks.inner == 1);
  CHECK(checks.outer == 0);

  int calls = 0;
  const auto handler = scrydantic::bind_handler<Policy>(
      [&calls](const Policy&) { ++calls; }, check_defaults);
  CHECK_FALSE(handler(R"({"count":"bad"})"));
  CHECK(calls == 0);
  const auto trusted = scrydantic::decode<Policy>(R"({"count":"bad"})");
  REQUIRE(trusted);
  CHECK(trusted->count == 0);
}

TEST_CASE("Checked encoding validates once and preserves either JSON spelling",
          "[contract]") {
  const auto bad = scrydantic::encode_checked(BadDefault{});
  REQUIRE_FALSE(bad);
  check_issue(bad.error(), IssueKind::violated_constraint, "$.count");
  CHECK(scrydantic::encode_checked(BadDefault{.count = 1}));

  struct Reply {
    Policy policy;
    scrydantic::Json raw;
  };
  Reply reply{.policy = {.count = 2, .skipped = {}}, .raw = {.text = "[ 1.0 ]"}};
  checks = {};
  const auto canonical = scrydantic::encode_checked(reply);
  const auto verbatim = scrydantic::encode_verbatim_checked(reply);
  REQUIRE(canonical);
  REQUIRE(verbatim);
  CHECK(checks.member == 2);
  CHECK(checks.inner == 2);
  CHECK(canonical->text == scrydantic::encode(reply).value().text);
  CHECK(verbatim->text == scrydantic::encode_verbatim(reply).value().text);
  CHECK(canonical->text != verbatim->text);
  reply.policy.count = -1;
  const auto rejected = scrydantic::encode_checked(reply);
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$.policy.count environment setting is invalid");
  CHECK(rejected.error().model_message == "$.policy.count must be positive");
  CHECK(checks.member == 3);

  for (const auto& result :
       {scrydantic::encode_checked(std::numeric_limits<double>::quiet_NaN()),
        scrydantic::encode_checked(std::string{"\xFF"}),
        scrydantic::encode_checked(scrydantic::Json{.text = "["})}) {
    REQUIRE_FALSE(result);
    CHECK(result.error().issues.empty());
    CHECK(result.error().model_message.empty());
    CHECK_FALSE(result.error().message.empty());
  }
}
} // namespace

namespace contract_tools {

inline int calls{};

[[= scrydantic::tool{"Inspect a batch"}]] inline int inspect(BadDefault batch) {
  ++calls;
  return batch.count;
}

// The language applies this default at the call site. Reflection cannot
// inspect it, even with validate_defaults enabled.
[[= scrydantic::tool{"Use a function default"}]] inline int
    function_default([[= scrydantic::range{.min = 1}]] int count = 0) {
  return count;
}
} // namespace contract_tools

TEST_CASE("Reflected tools check models but cannot inspect C++ default arguments",
          "[contract]") {
  const auto tools = scrydantic::bind<^^contract_tools>(check_defaults);
  REQUIRE(tools.size() == 2);
  contract_tools::calls = 0;
  const auto rejected = tools[0].invoke("{}");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().stage == scrydantic::ErrorStage::invalid_default);
  CHECK(contract_tools::calls == 0);
  CHECK(tools[0].invoke(R"({"count":2})"));
  CHECK(contract_tools::calls == 1);
  const auto omitted = tools[1].invoke("{}");
  REQUIRE(omitted);
  CHECK(omitted->text == "0");
  CHECK_FALSE(tools[1].invoke(R"({"count":0})"));
}
