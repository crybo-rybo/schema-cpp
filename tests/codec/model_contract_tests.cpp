// Compare operations on the same declarations. Keep their intentional
// differences visible even as the defaults and encoding options evolve.
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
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
} // namespace
