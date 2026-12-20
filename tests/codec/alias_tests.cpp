// A legacy spelling is an input-only name for a canonical field.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct[[= scrydantic::rename_all{scrydantic::camel_case}]] User {
  [[
    = scrydantic::alias{"userName"}, = scrydantic::alias{"login"},
    = scrydantic::length{.min = 3}
  ]] std::string username;
  [[ = scrydantic::alias{"old-id"}, = scrydantic::skip_null ]] std::optional<int>
      user_id;
  [[
    = scrydantic::alias{"old/quota"}, = scrydantic::range{.min = 1},
    = scrydantic::default_on_error
  ]] int quota = 5;
};

struct[[= scrydantic::ignore_unknown]] Account {
  [[= scrydantic::flatten]] User user;
  [[ = scrydantic::name{"team"}, = scrydantic::alias{"group"} ]] int team_id;
};

struct Envelope {
  User user;
};

struct Duplicate {
  [[ = scrydantic::alias{"old"}, = scrydantic::alias{"old"} ]] int count;
};

struct Same {
  [[= scrydantic::alias{"count"}]] int count;
};

struct Flattened {
  [[ = scrydantic::alias{"old"}, = scrydantic::flatten ]] User user;
};

struct[[= scrydantic::transparent]] Wrapper {
  [[= scrydantic::alias{"old"}]] int count;
};

static_assert(!scrydantic::SupportedValue<Duplicate>);
static_assert(!scrydantic::Decodable<Same>);
static_assert(!scrydantic::SupportedValue<Flattened>);
static_assert(!scrydantic::SupportedValue<Wrapper>);
static_assert(scrydantic::keys_v<User> ==
              std::array<std::string_view, 3>{"quota", "userId", "username"});
static_assert(scrydantic::fields_v<User>.size() == 3);
static_assert(mentions(scrydantic::schema_v<User>, "username"));
static_assert(!mentions(scrydantic::schema_v<User>, "userName"));
static_assert(!mentions(scrydantic::input_schema_v<Account>, "group"));
static_assert(!mentions(scrydantic::schema_v<scrydantic::patch_t<User>>, "login"));

} // namespace

namespace alias_tools {

[[= scrydantic::tool{"Return a username"}]] inline std::string login(User user) {
  return user.username;
}

[[= scrydantic::tool{"Get a count"}]] inline int
    count([[= scrydantic::alias{"n"}]] int number) {
  return number;
}

} // namespace alias_tools

TEST_CASE("old and current spellings populate one field and encode the same bytes") {
  for (const auto text :
       {R"({"username":"Ada","userId":1})", R"({"userName":"Ada","old-id":1})",
        R"({"login":"Ada","userId":1})"}) {
    CAPTURE(text);
    const auto view = scrydantic::JsonView::parse(text).value();
    for (const auto& user :
         {scrydantic::decode<User>(text), scrydantic::decode<User>(view)}) {
      REQUIRE(user);
      CHECK(scrydantic::encode(*user)->text ==
            R"({"quota":5,"userId":1,"username":"Ada"})");
      std::vector<std::string_view> keys;
      scrydantic::for_each_key_value(
          *user, [&](std::string_view key, const auto&) { keys.push_back(key); });
      CHECK(keys == std::vector<std::string_view>{"username", "userId", "quota"});
    }
  }
  const auto account = scrydantic::decode<Account>(
      R"({"ignored":1,"group":2,"userName":"Ada","old-id":null})");
  REQUIRE(account);
  CHECK(scrydantic::encode(*account)->text ==
        R"({"quota":5,"team":2,"username":"Ada"})");
  const auto unknown = scrydantic::decode<User>(R"({"login":"Ada","ignored":1})");
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().issues[0].unknown_key == "ignored");
}

TEST_CASE("multiple spellings conflict independently of order, value or recovery") {
  for (const auto text :
       {R"({"username":"Ada","login":"Ada"})", R"({"login":"Ada","username":"Ada"})",
        R"({"userName":"Ada","login":42})", R"({"login":42,"userName":"Ada"})",
        R"({"login":"Ada","quota":1,"old/quota":0})"}) {
    CAPTURE(text);
    const auto view = scrydantic::JsonView::parse(text).value();
    int recovered = 0;
    const auto recovery = [&](const scrydantic::Error&) { ++recovered; };
    for (const auto& result : {scrydantic::decode<User>(text, {}, recovery),
                               scrydantic::decode<User>(view, {}, recovery)}) {
      REQUIRE_FALSE(result);
      REQUIRE(result.error().issues.size() == 1);
      CHECK(result.error().issues[0].kind == scrydantic::IssueKind::conflicting_member);
      CHECK(result.error().model_message == result.error().message);
    }
    CHECK(recovered == 0);
  }
  const auto ambiguous =
      scrydantic::decode<Account>(R"({"team":1,"group":2,"login":"Ada"})");
  REQUIRE_FALSE(ambiguous);
  CHECK(scrydantic::json_pointer(ambiguous.error().issues[0].path) == "/team");
  CHECK(ambiguous.error().issues[0].reason ==
        R"(cannot be supplied with "group" because both name the same field)");
  const auto duplicate = scrydantic::decode<User>(R"({"login":"One","login":"Two"})");
  REQUIRE(duplicate);
  CHECK(duplicate->username == "Two");
  const auto strict = scrydantic::decode<User>(R"({"login":"One","login":"Two"})",
                                               {.reject_duplicate_keys = true});
  REQUIRE_FALSE(strict);
  CHECK(strict.error().issues[0].kind == scrydantic::IssueKind::invalid_json);
}

TEST_CASE(
    "supplied keys identify input errors, omitted keys use the canonical spelling") {
  auto missing = scrydantic::decode<User>("{}");
  REQUIRE_FALSE(missing);
  CHECK(missing.error().message == "$.username is a required member");
  auto bad = scrydantic::decode<Envelope>(R"({"user":{"userName":"Al"}})");
  REQUIRE_FALSE(bad);
  CHECK(bad.error().issues[0].kind == scrydantic::IssueKind::violated_constraint);
  CHECK(scrydantic::json_pointer(bad.error().issues[0].path) == "/user/userName");
  const auto null = scrydantic::decode<User>(R"({"login":null})");
  REQUIRE_FALSE(null);
  CHECK(scrydantic::json_pointer(null.error().issues[0].path) == "/login");

  std::vector<scrydantic::Error> recoveries{};
  const auto fallback = scrydantic::decode<User>(
      R"({"login":"Ada","old/quota":0})", {},
      [&](const scrydantic::Error& error) { recoveries.push_back(error); });
  REQUIRE(fallback);
  CHECK(fallback->quota == 5);
  REQUIRE(recoveries.size() == 1);
  CHECK(scrydantic::json_pointer(recoveries[0].issues[0].path) == "/old~1quota");
}

TEST_CASE("patches and bound tool arguments share the model's accepted spellings") {
  using Update = scrydantic::patch_t<Account>;
  const auto patch =
      scrydantic::decode<Update>(R"({"group":3,"old-id":null,"login":"Eve"})");
  REQUIRE(patch);
  CHECK(scrydantic::encode(*patch)->text ==
        R"({"team":3,"userId":null,"username":"Eve"})");
  CHECK_FALSE(scrydantic::decode<Update>(R"({"team":1,"group":2})"));
  const auto tools = scrydantic::bind<^^alias_tools::login>();
  CHECK_FALSE(tools[0].input_schema.text.contains("login"));
  const scrydantic::Json input{.text = R"({"login":"Ada"})"};
  CHECK(tools[0].invoke(input)->text == R"("Ada")");
  CHECK(tools[0].invoke(scrydantic::JsonView::parse(input).value())->text ==
        R"("Ada")");
  const auto bad =
      tools[0].invoke(scrydantic::Json{.text = R"({"username":"Ada","login":"Eve"})"});
  REQUIRE_FALSE(bad);
  CHECK(bad.error().stage == scrydantic::ErrorStage::arguments);

  const auto scalar = scrydantic::bind<^^alias_tools::count>();
  CHECK(scalar[0].invoke(scrydantic::Json{.text = R"({"n":3})"})->text == "3");
  CHECK_FALSE(scalar[0].invoke(scrydantic::Json{.text = R"({"number":2,"n":3})"}));
}
