// Member mapping annotations: skip, extra, and legacy input aliases.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <flat_map>
#include <functional>
#include <map>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace {

// ---- skip -------------------------------------------------------------------
namespace skip_cases {
class Cache {
public:
  explicit Cache(int value) : value_{value} {}
  int value() const { return value_; }

private:
  int value_{};
};

struct Session {
  int id;
  [[= scrydantic::skip]] Cache cache{7};
  [[= scrydantic::skip]] std::chrono::steady_clock::time_point timestamp{};
  std::string user;
};

struct Nested {
  [[= scrydantic::flatten]] Session session;
  [[= scrydantic::skip]] std::string secret = "internal";
};

struct Local {
  [[= scrydantic::skip]] int internal = 1;
  int visible = 2;
};
struct OnlyInternal {
  [[= scrydantic::skip]] int private_state = 1;
};

struct MissingInit {
  [[= scrydantic::skip]] int value;
};
struct NamedSkip {
  [[ = scrydantic::skip, = scrydantic::name{"id"} ]] int employee_id{};
};
struct Conflict {
  [[ = scrydantic::skip, = scrydantic::range{.min = 1} ]] int value = 0;
};
struct HiddenGroup {
  [[ = scrydantic::skip, = scrydantic::flatten ]] Local local{};
};
struct[[= scrydantic::transparent]] HiddenWrapper {
  [[= scrydantic::skip]] int value{};
};

template <typename Type>
concept HasCache = requires(Type value) { value.cache; };

static_assert(!scrydantic::SupportedValue<Cache>);
static_assert(scrydantic::SupportedValue<Nested>);
static_assert(mentions(scrydantic::supported_value_diagnostic<MissingInit>(),
                       "scrydantic::skip requires a default member initializer"));
static_assert(mentions(scrydantic::supported_value_diagnostic<NamedSkip>(),
                       "cannot combine scrydantic::skip with scrydantic::name"));
static_assert(!scrydantic::Encodable<Conflict> && !scrydantic::Decodable<HiddenGroup> &&
              !scrydantic::SupportedValue<HiddenWrapper>);
static_assert(scrydantic::keys_v<Nested> ==
              std::array<std::string_view, 2>{"id", "user"});
static_assert(scrydantic::fields_v<Nested>.size() == 2 &&
              !HasCache<scrydantic::patch_t<Session>>);
static_assert(!mentions(scrydantic::schema_v<Nested>, "cache") &&
              !mentions(scrydantic::input_schema_v<Nested>, "secret"));
static_assert(mentions(scrydantic::schema_v<Local>, R"("default":2)"));
static_assert(scrydantic::keys_v<scrydantic::patch_t<Nested>> ==
                  scrydantic::keys_v<Nested> &&
              scrydantic::keys_v<OnlyInternal>.empty());
} // namespace skip_cases

TEST_CASE("skip keeps defaulted internal state out of JSON and patches") {
  using namespace skip_cases;
  auto decoded = scrydantic::decode<Nested>(R"({"user":"Ada","id":3})");
  REQUIRE(decoded);
  CHECK(decoded->session.cache.value() == 7);
  CHECK(decoded->secret == "internal");
  decoded->secret = "\xff";
  REQUIRE(scrydantic::validate(*decoded));
  CHECK(scrydantic::encode(*decoded)->text == R"({"id":3,"user":"Ada"})");
  std::vector<std::string_view> names;
  scrydantic::for_each_field(
      *decoded, [&](const auto& field, const auto&) { names.push_back(field.key); });
  CHECK(names == std::vector<std::string_view>{"id", "user"});
  CHECK_FALSE(scrydantic::decode<Nested>(R"({"id":3,"user":"Ada","cache":1})"));
  CHECK(scrydantic::encode(OnlyInternal{})->text == "{}");
  CHECK(scrydantic::decode<OnlyInternal>("{}")->private_state == 1);

  Session before{.id = 1, .cache = Cache{42}, .user = "Ada"};
  Session after{.id = 2, .cache = Cache{90}, .user = "Ada"};
  auto patch = scrydantic::diff(before, after);
  CHECK(scrydantic::encode(patch)->text == R"({"id":2})");
  REQUIRE(scrydantic::apply_patch(before, patch));
  CHECK(before.cache.value() == 42);
  CHECK(before.id == 2);
  CHECK_FALSE(scrydantic::decode<scrydantic::patch_t<Session>>(R"({"cache":1})"));
}

// ---- extra ------------------------------------------------------------------
namespace extra_cases {
struct Record {
  int id;
  [[= scrydantic::extra]] std::unordered_map<std::string, scrydantic::Json> unknown;
};
struct Limit {
  [[= scrydantic::range{.min = 1}]] int amount;
};
struct FlatExtra {
  int id;
  [[= scrydantic::extra]] std::flat_map<std::string, Limit, std::greater<>> more;
};
struct Limits;
scrydantic::Status check_limits(const Limits&);
int checks{};
struct[[= scrydantic::check<&check_limits>]] Limits {
  [[= scrydantic::extra]] std::map<std::string, std::vector<Limit>, std::greater<>>
      by_name;
};
scrydantic::Status check_limits(const Limits&) {
  ++checks;
  return {};
}
struct[[= scrydantic::rename_all{scrydantic::camel_case}]] Service {
  [[= scrydantic::flatten]] Limits extensions;
  std::string display_name;
};
struct[[ = scrydantic::tag{"event"}, = scrydantic::tag_key{"kind"} ]] Event {
  [[ = scrydantic::skip_null, = scrydantic::alias{"legacy"} ]] std::optional<int> name;
  [[= scrydantic::extra]] std::map<std::string, int> more;
};
struct Open {
  [[= scrydantic::extra]] std::map<std::string, int> values{{"initial", 4}};
};
struct Node {
  int value;
  [[= scrydantic::extra]] std::map<std::string, Node> branches;
};
struct WithSkip {
  [[= scrydantic::skip]] int internal = 11;
  [[= scrydantic::extra]] std::map<std::string, int> values;
};

struct BadKey {
  [[= scrydantic::extra]] std::map<int, int> values;
};
struct NonMap {
  [[= scrydantic::extra]] int rest;
};
struct NamedExtra {
  [[ = scrydantic::extra, = scrydantic::name{"more"} ]] std::map<std::string, int> rest;
};
struct[[= scrydantic::ignore_unknown]] IgnoredExtra {
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};
struct RepeatedExtra {
  [[= scrydantic::flatten]] Limits data;
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};
struct AliasedExtra {
  [[ = scrydantic::extra, = scrydantic::alias{"fields"} ]] std::map<std::string, int>
      values;
};
struct FlattenedExtra {
  [[ = scrydantic::extra, = scrydantic::flatten ]] Limits limits;
};
struct[[= scrydantic::ignore_unknown]] AmbiguousExtra {
  [[= scrydantic::flatten]] Limits limits;
};

template <typename Type>
concept HasStore = requires(Type value) { value.unknown; };

static_assert(mentions(scrydantic::supported_value_diagnostic<NonMap>(),
                       "scrydantic::extra requires a std::map, std::flat_map or "
                       "std::unordered_map with std::string keys"));
static_assert(mentions(scrydantic::supported_value_diagnostic<NamedExtra>(),
                       "cannot combine scrydantic::extra with scrydantic::name"));
static_assert(
    mentions(scrydantic::supported_value_diagnostic<IgnoredExtra>(),
             "cannot combine scrydantic::extra with scrydantic::ignore_unknown"));
static_assert(mentions(scrydantic::supported_value_diagnostic<RepeatedExtra>(),
                       "has more than one scrydantic::extra member after flattening"));
static_assert(!scrydantic::SupportedValue<BadKey> &&
              !scrydantic::Decodable<AliasedExtra> &&
              !scrydantic::Encodable<FlattenedExtra> &&
              !scrydantic::SupportedValue<AmbiguousExtra>);
static_assert(scrydantic::keys_v<Record> == std::array<std::string_view, 1>{"id"} &&
              scrydantic::fields_v<Service>.size() == 1 &&
              !HasStore<scrydantic::patch_t<Record>>);
static_assert(
    scrydantic::schema_v<Record> ==
    R"({"additionalProperties":{},"properties":{"id":{"type":"integer"}},"required":["id"],"type":"object"})");
static_assert(
    mentions(scrydantic::input_schema_v<Service>,
             R"("additionalProperties":{"items":{"additionalProperties":false)") &&
    !mentions(scrydantic::schema_v<Service>, "by_name") &&
    mentions(scrydantic::schema_v<Node>, R"("additionalProperties":{"$ref":)") &&
    mentions(scrydantic::schema_v<scrydantic::patch_t<Record>>,
             R"("additionalProperties":false)"));

// Aliases name a declared field, so the open schema keeps them out of the
// extension namespace.
struct Renamed {
  [[ = scrydantic::alias{"old"}, = scrydantic::alias{"former"} ]] int id;
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};
struct[[= scrydantic::keyword{"propertyNames", R"({"maxLength":8})"}]] KeyedExtra {
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};
struct[[= scrydantic::keyword{"propertyNames", R"({"maxLength":8})"}]] KeyedClosed {
  int id;
};
[[= scrydantic::tool{"Store a renamed record"}]] inline int store(Renamed record) {
  return record.id;
}
static_assert(!scrydantic::SupportedValue<KeyedExtra>);
static_assert(scrydantic::SupportedValue<KeyedClosed>);
static_assert(
    scrydantic::schema_v<Renamed> ==
    R"({"additionalProperties":{"type":"integer"},"properties":{"id":{"type":"integer"}},"propertyNames":{"not":{"enum":["former","old"]}},"required":["id"],"type":"object"})");
static_assert(scrydantic::schema_v<Renamed, scrydantic::SchemaMode::compact> ==
              scrydantic::schema_v<Renamed>);
static_assert(mentions(scrydantic::schema_v<Event>,
                       R"("propertyNames":{"not":{"enum":["legacy"]}})"));
static_assert(!mentions(scrydantic::schema_v<Record>, "propertyNames"));
} // namespace extra_cases

TEST_CASE("an open schema excludes input aliases from its extension names") {
  using namespace extra_cases;
  const auto conflict = scrydantic::decode<Renamed>(R"({"id":1,"old":2})");
  REQUIRE_FALSE(conflict);
  REQUIRE(conflict.error().issues.size() == 1);
  CHECK(conflict.error().issues[0].kind == scrydantic::IssueKind::conflicting_member);
  const auto legacy = scrydantic::decode<Renamed>(R"({"former":3,"x":4})");
  REQUIRE(legacy);
  CHECK(legacy->id == 3);
  CHECK(legacy->rest == std::map<std::string, int>{{"x", 4}});

  const auto tools = scrydantic::bind<^^store>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text == scrydantic::input_schema_v<Renamed>);
  CHECK(tools[0].input_schema.text.contains(
      R"("propertyNames":{"not":{"enum":["former","old"]}})"));
  const auto rejected = tools[0].invoke(R"({"id":1,"old":2})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().stage == scrydantic::ErrorStage::arguments);
}

TEST_CASE(
    "extra maps preserve unknown properties across containers, tags and patches") {
  using namespace extra_cases;
  constexpr std::string_view flat_wire =
      R"({"a":{"amount":1},"id":3,"z":{"amount":2}})";
  auto flat = scrydantic::decode<FlatExtra>(flat_wire);
  REQUIRE(flat);
  CHECK(flat->more.begin()->first == "z");
  CHECK(scrydantic::encode_checked(*flat)->text == flat_wire);
  flat->more.at("z").amount = 0;
  CHECK(scrydantic::json_path(scrydantic::validate(*flat).error().issues[0].path) ==
        "$.z.amount");
  flat->more.emplace("id", Limit{1});
  CHECK_FALSE(scrydantic::encode(*flat));

  constexpr std::string_view raw_wire =
      R"({"z": [ 2, 1 ], "id":5, "a":{"z":3, "x": 1}})";
  auto record = scrydantic::decode<Record>(raw_wire);
  REQUIRE(record);
  CHECK(record->unknown.at("z").text == "[ 2, 1 ]");
  CHECK(scrydantic::decode<Record>(scrydantic::JsonView::parse(raw_wire).value())
            ->unknown.at("z")
            .text == "[ 2, 1 ]");
  using Patch = scrydantic::patch_t<Record>;
  CHECK_FALSE(scrydantic::decode<Patch>(R"({"z":4})"));
  REQUIRE(scrydantic::apply_patch(*record,
                                  scrydantic::decode<Patch>(R"({"id":6})").value()));
  CHECK(scrydantic::encode(*record)->text == R"({"a":{"x":1,"z":3},"id":6,"z":[2,1]})");
  CHECK(scrydantic::encode_verbatim(*record)->text ==
        R"({"a":{"z":3, "x": 1},"id":6,"z":[ 2, 1 ]})");
  record->unknown["a"].text = "[bad";
  CHECK(scrydantic::encode(*record).error().message == "$.a is not valid JSON");

  checks = 0;
  auto service = scrydantic::decode<Service>(
      R"({"z":[{"amount":3}],"displayName":"api","a":[{"amount":1}]})");
  REQUIRE(service);
  CHECK(checks == 1);
  CHECK(scrydantic::encode(*service)->text ==
        R"({"a":[{"amount":1}],"displayName":"api","z":[{"amount":3}]})");
  service->extensions.by_name["q/r"] = {{.amount = 1}, {.amount = 0}};
  const auto validation = scrydantic::validate(*service);
  REQUIRE_FALSE(validation);
  CHECK(scrydantic::json_pointer(validation.error().issues[0].path) ==
        "/q~1r/1/amount");
  CHECK(scrydantic::decode<Service>(
            R"({"displayName":"api","q/r":[{"amount":1},{"amount":0}]})")
            .error()
            .issues == validation.error().issues);
  CHECK_FALSE(scrydantic::encode_checked(*service));
  CHECK_FALSE(scrydantic::apply_patch(*service, scrydantic::patch_t<Service>{}));
  CHECK_FALSE(scrydantic::decode<Service>(R"({"displayName":0,"x":[]})"));
  CHECK(checks == 2);
}

TEST_CASE("extra maps handle tags, extension-only objects, comparators and aliases") {
  using namespace extra_cases;
  auto tagged =
      scrydantic::decode<std::variant<Event>>(R"({"kind":"event","z":2,"a":1,"m":4})");
  REQUIRE(tagged);
  auto& event = std::get<Event>(*tagged);
  CHECK(scrydantic::encode(*tagged)->text == R"({"a":1,"kind":"event","m":4,"z":2})");
  for (const auto key : {"name", "legacy", "kind"}) {
    event.more.emplace(key, 7);
    std::string buffer{"prefix"};
    const auto status = scrydantic::encode_into(*tagged, buffer);
    REQUIRE_FALSE(status);
    CHECK(status.error().message ==
          "$." + std::string{key} + " conflicts with a declared JSON key");
    CHECK(status.error().model_message.empty());
    CHECK(buffer == "prefix");
    event.more.erase(key);
  }
  event.more.emplace("\xff", 4);
  CHECK_FALSE(scrydantic::encode(*tagged));

  CHECK(scrydantic::encode(scrydantic::decode<Open>(R"({"x":2})").value())->text ==
        R"({"x":2})");
  CHECK(scrydantic::encode(scrydantic::decode<Open>("{}").value())->text == "{}");
  const auto hidden = scrydantic::decode<WithSkip>(R"({"internal":42})");
  REQUIRE(hidden);
  CHECK(hidden->internal == 11);
  CHECK(hidden->values.at("internal") == 42);
  constexpr std::string_view tree = R"({"child":{"value":2},"value":1})";
  CHECK(scrydantic::encode(scrydantic::decode<Node>(tree).value())->text == tree);

  struct Equivalent {
    bool operator()(std::string_view, std::string_view) const { return false; }
  };
  struct Restricted {
    [[= scrydantic::extra]] std::map<std::string, int, Equivalent> values;
  };
  const auto dup = scrydantic::decode<Restricted>(R"({"x":1,"y":2})");
  REQUIRE_FALSE(dup);
  CHECK(dup.error().issues[0].kind == scrydantic::IssueKind::conflicting_member);
  CHECK(scrydantic::json_pointer(dup.error().issues[0].path) == "/y");

  struct Borrowed {
    std::string a;
    [[= scrydantic::extra]] std::map<std::string, std::string_view> views;
  };
  std::string output(64, 'x');
  const Borrowed aliased{.a = std::string(256, 'a'),
                         .views = {{"z", std::string_view{output}.substr(3)}}};
  const auto expected = output + scrydantic::encode(aliased)->text;
  REQUIRE(scrydantic::encode_verbatim_into(aliased, output));
  CHECK(output == expected);
}

// ---- alias ------------------------------------------------------------------
namespace alias_cases {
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
struct[[ = scrydantic::tag{"event"}, = scrydantic::tag_key{"kind"} ]] TagCollision {
  [[= scrydantic::alias{"kind"}]] int id;
};
struct[[= scrydantic::rename_all{scrydantic::camel_case}]] FieldCollision {
  int user_id;
  [[ = scrydantic::name{"login"}, = scrydantic::alias{"userId"} ]] int handle;
};
struct Left {
  [[= scrydantic::alias{"legacy"}]] int id;
};
struct Right {
  [[= scrydantic::alias{"legacy"}]] int name;
};
struct FlatCollision {
  [[= scrydantic::flatten]] Left left;
  [[= scrydantic::flatten]] Right right;
};

[[= scrydantic::tool{"Return a username"}]] inline std::string login(User user) {
  return user.username;
}
[[= scrydantic::tool{"Get a count"}]] inline int
    count([[= scrydantic::alias{"n"}]] int number) {
  return number;
}
[[= scrydantic::tool{"Add two values"}]] inline int
    bad_add([[= scrydantic::alias{"count"}]] int left, int count) {
  return left + count;
}

static_assert(!scrydantic::SupportedValue<Duplicate> && !scrydantic::Decodable<Same> &&
              !scrydantic::SupportedValue<Flattened> &&
              !scrydantic::SupportedValue<Wrapper>);
static_assert(
    mentions(scrydantic::supported_value_diagnostic<std::variant<TagCollision>>(),
             R"(has the JSON key "kind", which carries the variant's tag)"));
static_assert(mentions(
    scrydantic::supported_value_diagnostic<FieldCollision>(),
    R"(has members user_id and handle that both map to the JSON key "userId")"));
static_assert(mentions(
    scrydantic::supported_value_diagnostic<FlatCollision>(),
    R"(has members left.id and right.name that both map to the JSON key "legacy")"));
static_assert(mentions(scrydantic::tools_diagnostic<^^bad_add>(),
                       R"(which both map to the JSON key "count")"));
static_assert(scrydantic::keys_v<User> ==
                  std::array<std::string_view, 3>{"quota", "userId", "username"} &&
              scrydantic::fields_v<User>.size() == 3);
static_assert(mentions(scrydantic::schema_v<User>, "username") &&
              !mentions(scrydantic::schema_v<User>, "userName") &&
              !mentions(scrydantic::input_schema_v<Account>, "group") &&
              !mentions(scrydantic::schema_v<scrydantic::patch_t<User>>, "login"));
} // namespace alias_cases

TEST_CASE(
    "aliases map legacy input keys, reject conflicts and work in patches and tools") {
  using namespace alias_cases;
  for (const auto text :
       {R"({"username":"Ada","userId":1})", R"({"userName":"Ada","old-id":1})",
        R"({"login":"Ada","userId":1})"}) {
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
  CHECK(scrydantic::encode(
            scrydantic::decode<Account>(
                R"({"ignored":1,"group":2,"userName":"Ada","old-id":null})")
                .value())
            ->text == R"({"quota":5,"team":2,"username":"Ada"})");
  CHECK(scrydantic::decode<User>(R"({"login":"Ada","ignored":1})")
            .error()
            .issues[0]
            .unknown_key == "ignored");

  for (const auto text :
       {R"({"username":"Ada","login":"Ada"})", R"({"login":"Ada","username":"Ada"})",
        R"({"userName":"Ada","login":42})", R"({"login":42,"userName":"Ada"})",
        R"({"login":"Ada","quota":1,"old/quota":0})"}) {
    const auto view = scrydantic::JsonView::parse(text).value();
    int recovered = 0;
    const auto rec = [&](const scrydantic::Error&) { ++recovered; };
    for (const auto& result : {scrydantic::decode<User>(text, {}, rec),
                               scrydantic::decode<User>(view, {}, rec)}) {
      REQUIRE_FALSE(result);
      REQUIRE(result.error().issues.size() == 1);
      CHECK(result.error().issues[0].kind == scrydantic::IssueKind::conflicting_member);
      CHECK(result.error().model_message == result.error().message);
    }
    CHECK(recovered == 0);
  }
  const auto ambiguous =
      scrydantic::decode<Account>(R"({"team":1,"group":2,"login":"Ada"})");
  CHECK(scrydantic::json_pointer(ambiguous.error().issues[0].path) == "/team");
  CHECK(ambiguous.error().issues[0].reason ==
        R"(cannot be supplied with "group" because both name the same field)");
  CHECK(scrydantic::decode<User>(R"({"login":"One","login":"Two"})")->username ==
        "Two");
  CHECK(scrydantic::decode<User>(R"({"login":"One","login":"Two"})",
                                 {.reject_duplicate_keys = true})
            .error()
            .issues[0]
            .kind == scrydantic::IssueKind::invalid_json);
}

TEST_CASE("aliases report supplied keys on error and work in patches and tools") {
  using namespace alias_cases;
  CHECK(scrydantic::decode<User>("{}").error().message ==
        "$.username is a required member");
  CHECK(scrydantic::json_pointer(
            scrydantic::decode<Envelope>(R"({"user":{"userName":"Al"}})")
                .error()
                .issues[0]
                .path) == "/user/userName");
  CHECK(scrydantic::json_pointer(
            scrydantic::decode<User>(R"({"login":null})").error().issues[0].path) ==
        "/login");
  std::vector<scrydantic::Error> recoveries{};
  const auto fallback = scrydantic::decode<User>(
      R"({"login":"Ada","old/quota":0})", {},
      [&](const scrydantic::Error& error) { recoveries.push_back(error); });
  REQUIRE(fallback);
  CHECK(fallback->quota == 5);
  REQUIRE(recoveries.size() == 1);
  CHECK(scrydantic::json_pointer(recoveries[0].issues[0].path) == "/old~1quota");

  using Update = scrydantic::patch_t<Account>;
  const auto patch =
      scrydantic::decode<Update>(R"({"group":3,"old-id":null,"login":"Eve"})");
  REQUIRE(patch);
  CHECK(scrydantic::encode(*patch)->text ==
        R"({"team":3,"userId":null,"username":"Eve"})");
  CHECK_FALSE(scrydantic::decode<Update>(R"({"team":1,"group":2})"));
  const auto tools = scrydantic::bind<^^alias_cases::login>();
  CHECK_FALSE(tools[0].input_schema.text.contains("login"));
  const scrydantic::Json input{.text = R"({"login":"Ada"})"};
  CHECK(tools[0].invoke(input)->text == R"("Ada")");
  CHECK(tools[0].invoke(scrydantic::JsonView::parse(input).value())->text ==
        R"("Ada")");
  CHECK(tools[0]
            .invoke(scrydantic::Json{.text = R"({"username":"Ada","login":"Eve"})"})
            .error()
            .stage == scrydantic::ErrorStage::arguments);
  const auto scalar = scrydantic::bind<^^alias_cases::count>();
  CHECK(scalar[0].invoke(scrydantic::Json{.text = R"({"n":3})"})->text == "3");
  CHECK_FALSE(scalar[0].invoke(scrydantic::Json{.text = R"({"number":2,"n":3})"}));
}

} // namespace
