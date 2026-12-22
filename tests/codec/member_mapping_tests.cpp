// Member mapping annotations: skip, extra, and legacy input aliases.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <flat_map>
#include <functional>
#include <map>
#include <optional>
#include <schemacpp/schemacpp.hpp>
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
  [[= schemacpp::skip]] Cache cache{7};
  [[= schemacpp::skip]] std::chrono::steady_clock::time_point timestamp{};
  std::string user;
};

struct Nested {
  [[= schemacpp::flatten]] Session session;
  [[= schemacpp::skip]] std::string secret = "internal";
};

struct Local {
  [[= schemacpp::skip]] int internal = 1;
  int visible = 2;
};
struct OnlyInternal {
  [[= schemacpp::skip]] int private_state = 1;
};

struct MissingInit {
  [[= schemacpp::skip]] int value;
};
struct NamedSkip {
  [[ = schemacpp::skip, = schemacpp::name{"id"} ]] int employee_id{};
};
struct Conflict {
  [[ = schemacpp::skip, = schemacpp::range{.min = 1} ]] int value = 0;
};
struct HiddenGroup {
  [[ = schemacpp::skip, = schemacpp::flatten ]] Local local{};
};
struct[[= schemacpp::transparent]] HiddenWrapper {
  [[= schemacpp::skip]] int value{};
};

template <typename Type>
concept HasCache = requires(Type value) { value.cache; };

static_assert(!schemacpp::SupportedValue<Cache>);
static_assert(schemacpp::SupportedValue<Nested>);
static_assert(mentions(schemacpp::supported_value_diagnostic<MissingInit>(),
                       "schemacpp::skip requires a default member initializer"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NamedSkip>(),
                       "cannot combine schemacpp::skip with schemacpp::name"));
static_assert(!schemacpp::Encodable<Conflict> && !schemacpp::Decodable<HiddenGroup> &&
              !schemacpp::SupportedValue<HiddenWrapper>);
static_assert(schemacpp::keys_v<Nested> ==
              std::array<std::string_view, 2>{"id", "user"});
static_assert(schemacpp::fields_v<Nested>.size() == 2 &&
              !HasCache<schemacpp::patch_t<Session>>);
static_assert(!mentions(schemacpp::schema_v<Nested>, "cache") &&
              !mentions(schemacpp::input_schema_v<Nested>, "secret"));
static_assert(mentions(schemacpp::schema_v<Local>, R"("default":2)"));
static_assert(schemacpp::keys_v<schemacpp::patch_t<Nested>> ==
                  schemacpp::keys_v<Nested> &&
              schemacpp::keys_v<OnlyInternal>.empty());
} // namespace skip_cases

TEST_CASE("skip keeps defaulted internal state out of JSON and patches") {
  using namespace skip_cases;
  auto decoded = schemacpp::decode<Nested>(R"({"user":"Ada","id":3})");
  REQUIRE(decoded);
  CHECK(decoded->session.cache.value() == 7);
  CHECK(decoded->secret == "internal");
  decoded->secret = "\xff";
  REQUIRE(schemacpp::validate(*decoded));
  CHECK(schemacpp::encode(*decoded)->text == R"({"id":3,"user":"Ada"})");
  std::vector<std::string_view> names;
  schemacpp::for_each_field(
      *decoded, [&](const auto& field, const auto&) { names.push_back(field.key); });
  CHECK(names == std::vector<std::string_view>{"id", "user"});
  CHECK_FALSE(schemacpp::decode<Nested>(R"({"id":3,"user":"Ada","cache":1})"));
  CHECK(schemacpp::encode(OnlyInternal{})->text == "{}");
  CHECK(schemacpp::decode<OnlyInternal>("{}")->private_state == 1);

  Session before{.id = 1, .cache = Cache{42}, .user = "Ada"};
  Session after{.id = 2, .cache = Cache{90}, .user = "Ada"};
  auto patch = schemacpp::diff(before, after);
  CHECK(schemacpp::encode(patch)->text == R"({"id":2})");
  REQUIRE(schemacpp::apply_patch(before, patch));
  CHECK(before.cache.value() == 42);
  CHECK(before.id == 2);
  CHECK_FALSE(schemacpp::decode<schemacpp::patch_t<Session>>(R"({"cache":1})"));
}

// ---- extra ------------------------------------------------------------------
namespace extra_cases {
struct Record {
  int id;
  [[= schemacpp::extra]] std::unordered_map<std::string, schemacpp::Json> unknown;
};
struct Limit {
  [[= schemacpp::range{.min = 1}]] int amount;
};
struct FlatExtra {
  int id;
  [[= schemacpp::extra]] std::flat_map<std::string, Limit, std::greater<>> more;
};
struct Limits;
schemacpp::Status check_limits(const Limits&);
int checks{};
struct[[= schemacpp::check<&check_limits>]] Limits {
  [[= schemacpp::extra]] std::map<std::string, std::vector<Limit>, std::greater<>>
      by_name;
};
schemacpp::Status check_limits(const Limits&) {
  ++checks;
  return {};
}
struct[[= schemacpp::rename_all{schemacpp::camel_case}]] Service {
  [[= schemacpp::flatten]] Limits extensions;
  std::string display_name;
};
struct[[ = schemacpp::tag{"event"}, = schemacpp::tag_key{"kind"} ]] Event {
  [[ = schemacpp::skip_null, = schemacpp::alias{"legacy"} ]] std::optional<int> name;
  [[= schemacpp::extra]] std::map<std::string, int> more;
};
struct Open {
  [[= schemacpp::extra]] std::map<std::string, int> values{{"initial", 4}};
};
struct Node {
  int value;
  [[= schemacpp::extra]] std::map<std::string, Node> branches;
};
struct WithSkip {
  [[= schemacpp::skip]] int internal = 11;
  [[= schemacpp::extra]] std::map<std::string, int> values;
};

struct BadKey {
  [[= schemacpp::extra]] std::map<int, int> values;
};
struct NonMap {
  [[= schemacpp::extra]] int rest;
};
struct NamedExtra {
  [[ = schemacpp::extra, = schemacpp::name{"more"} ]] std::map<std::string, int> rest;
};
struct[[= schemacpp::ignore_unknown]] IgnoredExtra {
  [[= schemacpp::extra]] std::map<std::string, int> rest;
};
struct RepeatedExtra {
  [[= schemacpp::flatten]] Limits data;
  [[= schemacpp::extra]] std::map<std::string, int> rest;
};
struct AliasedExtra {
  [[ = schemacpp::extra, = schemacpp::alias{"fields"} ]] std::map<std::string, int>
      values;
};
struct FlattenedExtra {
  [[ = schemacpp::extra, = schemacpp::flatten ]] Limits limits;
};
struct[[= schemacpp::ignore_unknown]] AmbiguousExtra {
  [[= schemacpp::flatten]] Limits limits;
};

template <typename Type>
concept HasStore = requires(Type value) { value.unknown; };

static_assert(mentions(schemacpp::supported_value_diagnostic<NonMap>(),
                       "schemacpp::extra requires a std::map, std::flat_map or "
                       "std::unordered_map with std::string keys"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NamedExtra>(),
                       "cannot combine schemacpp::extra with schemacpp::name"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<IgnoredExtra>(),
             "cannot combine schemacpp::extra with schemacpp::ignore_unknown"));
static_assert(mentions(schemacpp::supported_value_diagnostic<RepeatedExtra>(),
                       "has more than one schemacpp::extra member after flattening"));
static_assert(!schemacpp::SupportedValue<BadKey> &&
              !schemacpp::Decodable<AliasedExtra> &&
              !schemacpp::Encodable<FlattenedExtra> &&
              !schemacpp::SupportedValue<AmbiguousExtra>);
static_assert(schemacpp::keys_v<Record> == std::array<std::string_view, 1>{"id"} &&
              schemacpp::fields_v<Service>.size() == 1 &&
              !HasStore<schemacpp::patch_t<Record>>);
static_assert(
    schemacpp::schema_v<Record> ==
    R"({"additionalProperties":{},"properties":{"id":{"type":"integer"}},"required":["id"],"type":"object"})");
static_assert(
    mentions(schemacpp::input_schema_v<Service>,
             R"("additionalProperties":{"items":{"additionalProperties":false)") &&
    !mentions(schemacpp::schema_v<Service>, "by_name") &&
    mentions(schemacpp::schema_v<Node>, R"("additionalProperties":{"$ref":)") &&
    mentions(schemacpp::schema_v<schemacpp::patch_t<Record>>,
             R"("additionalProperties":false)"));

// Aliases name a declared field, so the open schema keeps them out of the
// extension namespace.
struct Renamed {
  [[ = schemacpp::alias{"old"}, = schemacpp::alias{"former"} ]] int id;
  [[= schemacpp::extra]] std::map<std::string, int> rest;
};
struct[[= schemacpp::keyword{"propertyNames", R"({"maxLength":8})"}]] KeyedExtra {
  [[= schemacpp::extra]] std::map<std::string, int> rest;
};
struct[[= schemacpp::keyword{"propertyNames", R"({"maxLength":8})"}]] KeyedClosed {
  int id;
};
[[= schemacpp::tool{"Store a renamed record"}]] inline int store(Renamed record) {
  return record.id;
}
static_assert(!schemacpp::SupportedValue<KeyedExtra>);
static_assert(schemacpp::SupportedValue<KeyedClosed>);
static_assert(
    schemacpp::schema_v<Renamed> ==
    R"({"additionalProperties":{"type":"integer"},"properties":{"id":{"type":"integer"}},"propertyNames":{"not":{"enum":["former","old"]}},"required":["id"],"type":"object"})");
static_assert(schemacpp::schema_v<Renamed, schemacpp::SchemaMode::compact> ==
              schemacpp::schema_v<Renamed>);
static_assert(mentions(schemacpp::schema_v<Event>,
                       R"("propertyNames":{"not":{"enum":["legacy"]}})"));
static_assert(!mentions(schemacpp::schema_v<Record>, "propertyNames"));
} // namespace extra_cases

TEST_CASE("an open schema excludes input aliases from its extension names") {
  using namespace extra_cases;
  const auto conflict = schemacpp::decode<Renamed>(R"({"id":1,"old":2})");
  REQUIRE_FALSE(conflict);
  REQUIRE(conflict.error().issues.size() == 1);
  CHECK(conflict.error().issues[0].kind == schemacpp::IssueKind::conflicting_member);
  const auto legacy = schemacpp::decode<Renamed>(R"({"former":3,"x":4})");
  REQUIRE(legacy);
  CHECK(legacy->id == 3);
  CHECK(legacy->rest == std::map<std::string, int>{{"x", 4}});

  const auto tools = schemacpp::bind<^^store>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text == schemacpp::input_schema_v<Renamed>);
  CHECK(tools[0].input_schema.text.contains(
      R"("propertyNames":{"not":{"enum":["former","old"]}})"));
  const auto rejected = tools[0].invoke(R"({"id":1,"old":2})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().stage == schemacpp::ErrorStage::arguments);
}

TEST_CASE(
    "extra maps preserve unknown properties across containers, tags and patches") {
  using namespace extra_cases;
  constexpr std::string_view flat_wire =
      R"({"a":{"amount":1},"id":3,"z":{"amount":2}})";
  auto flat = schemacpp::decode<FlatExtra>(flat_wire);
  REQUIRE(flat);
  CHECK(flat->more.begin()->first == "z");
  CHECK(schemacpp::encode(*flat, {.validate = true})->text == flat_wire);
  flat->more.at("z").amount = 0;
  CHECK(schemacpp::json_path(schemacpp::validate(*flat).error().issues[0].path) ==
        "$.z.amount");
  flat->more.emplace("id", Limit{1});
  CHECK_FALSE(schemacpp::encode(*flat));

  constexpr std::string_view raw_wire =
      R"({"z": [ 2, 1 ], "id":5, "a":{"z":3, "x": 1}})";
  auto record = schemacpp::decode<Record>(raw_wire);
  REQUIRE(record);
  CHECK(record->unknown.at("z").text == "[ 2, 1 ]");
  CHECK(schemacpp::decode<Record>(schemacpp::JsonView::parse(raw_wire).value())
            ->unknown.at("z")
            .text == "[ 2, 1 ]");
  using Patch = schemacpp::patch_t<Record>;
  CHECK_FALSE(schemacpp::decode<Patch>(R"({"z":4})"));
  REQUIRE(
      schemacpp::apply_patch(*record, schemacpp::decode<Patch>(R"({"id":6})").value()));
  CHECK(schemacpp::encode(*record)->text == R"({"a":{"z":3,"x":1},"id":6,"z":[2,1]})");
  CHECK(
      schemacpp::encode(*record, {.json = schemacpp::JsonSpelling::canonical})->text ==
      R"({"a":{"x":1,"z":3},"id":6,"z":[2,1]})");
  CHECK(schemacpp::encode(*record, {.json = schemacpp::JsonSpelling::verbatim})->text ==
        R"({"a":{"z":3, "x": 1},"id":6,"z":[ 2, 1 ]})");
  record->unknown["a"].text = "[bad";
  CHECK(schemacpp::encode(*record).error().message == "$.a is not valid JSON");

  checks = 0;
  auto service = schemacpp::decode<Service>(
      R"({"z":[{"amount":3}],"displayName":"api","a":[{"amount":1}]})");
  REQUIRE(service);
  CHECK(checks == 1);
  CHECK(schemacpp::encode(*service)->text ==
        R"({"a":[{"amount":1}],"displayName":"api","z":[{"amount":3}]})");
  service->extensions.by_name["q/r"] = {{.amount = 1}, {.amount = 0}};
  const auto validation = schemacpp::validate(*service);
  REQUIRE_FALSE(validation);
  CHECK(schemacpp::json_pointer(validation.error().issues[0].path) == "/q~1r/1/amount");
  CHECK(schemacpp::decode<Service>(
            R"({"displayName":"api","q/r":[{"amount":1},{"amount":0}]})")
            .error()
            .issues == validation.error().issues);
  CHECK_FALSE(schemacpp::encode(*service, {.validate = true}));
  CHECK_FALSE(schemacpp::apply_patch(*service, schemacpp::patch_t<Service>{}));
  CHECK_FALSE(schemacpp::decode<Service>(R"({"displayName":0,"x":[]})"));
  CHECK(checks == 2);
}

TEST_CASE("extra maps handle tags, extension-only objects, comparators and aliases") {
  using namespace extra_cases;
  auto tagged =
      schemacpp::decode<std::variant<Event>>(R"({"kind":"event","z":2,"a":1,"m":4})");
  REQUIRE(tagged);
  auto& event = std::get<Event>(*tagged);
  CHECK(schemacpp::encode(*tagged)->text == R"({"a":1,"kind":"event","m":4,"z":2})");
  for (const auto key : {"name", "legacy", "kind"}) {
    event.more.emplace(key, 7);
    std::string buffer{"prefix"};
    const auto status = schemacpp::encode_into(*tagged, buffer);
    REQUIRE_FALSE(status);
    CHECK(status.error().message ==
          "$." + std::string{key} + " conflicts with a declared JSON key");
    CHECK(status.error().model_message.empty());
    CHECK(buffer == "prefix");
    event.more.erase(key);
  }
  event.more.emplace("\xff", 4);
  CHECK_FALSE(schemacpp::encode(*tagged));

  CHECK(schemacpp::encode(schemacpp::decode<Open>(R"({"x":2})").value())->text ==
        R"({"x":2})");
  CHECK(schemacpp::encode(schemacpp::decode<Open>("{}").value())->text == "{}");
  const auto hidden = schemacpp::decode<WithSkip>(R"({"internal":42})");
  REQUIRE(hidden);
  CHECK(hidden->internal == 11);
  CHECK(hidden->values.at("internal") == 42);
  constexpr std::string_view tree = R"({"child":{"value":2},"value":1})";
  CHECK(schemacpp::encode(schemacpp::decode<Node>(tree).value())->text == tree);

  struct Equivalent {
    bool operator()(std::string_view, std::string_view) const { return false; }
  };
  struct Restricted {
    [[= schemacpp::extra]] std::map<std::string, int, Equivalent> values;
  };
  const auto dup = schemacpp::decode<Restricted>(R"({"x":1,"y":2})");
  REQUIRE_FALSE(dup);
  CHECK(dup.error().issues[0].kind == schemacpp::IssueKind::conflicting_member);
  CHECK(schemacpp::json_pointer(dup.error().issues[0].path) == "/y");

  struct Borrowed {
    std::string a;
    [[= schemacpp::extra]] std::map<std::string, std::string_view> views;
  };
  std::string output(64, 'x');
  const Borrowed aliased{.a = std::string(256, 'a'),
                         .views = {{"z", std::string_view{output}.substr(3)}}};
  const auto expected = output + schemacpp::encode(aliased)->text;
  REQUIRE(schemacpp::encode_into(aliased, output));
  CHECK(output == expected);
}

// ---- alias ------------------------------------------------------------------
namespace alias_cases {
struct[[= schemacpp::rename_all{schemacpp::camel_case}]] User {
  [[
    = schemacpp::alias{"userName"}, = schemacpp::alias{"login"},
    = schemacpp::length{.min = 3}
  ]] std::string username;
  [[ = schemacpp::alias{"old-id"}, = schemacpp::skip_null ]] std::optional<int> user_id;
  [[
    = schemacpp::alias{"old/quota"}, = schemacpp::range{.min = 1},
    = schemacpp::default_on_error
  ]] int quota = 5;
};
struct[[= schemacpp::ignore_unknown]] Account {
  [[= schemacpp::flatten]] User user;
  [[ = schemacpp::name{"team"}, = schemacpp::alias{"group"} ]] int team_id;
};
struct Envelope {
  User user;
};

struct Duplicate {
  [[ = schemacpp::alias{"old"}, = schemacpp::alias{"old"} ]] int count;
};
struct Same {
  [[= schemacpp::alias{"count"}]] int count;
};
struct Flattened {
  [[ = schemacpp::alias{"old"}, = schemacpp::flatten ]] User user;
};
struct[[= schemacpp::transparent]] Wrapper {
  [[= schemacpp::alias{"old"}]] int count;
};
struct[[ = schemacpp::tag{"event"}, = schemacpp::tag_key{"kind"} ]] TagCollision {
  [[= schemacpp::alias{"kind"}]] int id;
};
struct[[= schemacpp::rename_all{schemacpp::camel_case}]] FieldCollision {
  int user_id;
  [[ = schemacpp::name{"login"}, = schemacpp::alias{"userId"} ]] int handle;
};
struct Left {
  [[= schemacpp::alias{"legacy"}]] int id;
};
struct Right {
  [[= schemacpp::alias{"legacy"}]] int name;
};
struct FlatCollision {
  [[= schemacpp::flatten]] Left left;
  [[= schemacpp::flatten]] Right right;
};

[[= schemacpp::tool{"Return a username"}]] inline std::string login(User user) {
  return user.username;
}
[[= schemacpp::tool{"Get a count"}]] inline int
    count([[= schemacpp::alias{"n"}]] int number) {
  return number;
}
[[= schemacpp::tool{"Add two values"}]] inline int
    bad_add([[= schemacpp::alias{"count"}]] int left, int count) {
  return left + count;
}

static_assert(!schemacpp::SupportedValue<Duplicate> && !schemacpp::Decodable<Same> &&
              !schemacpp::SupportedValue<Flattened> &&
              !schemacpp::SupportedValue<Wrapper>);
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<TagCollision>>(),
             R"(has the JSON key "kind", which carries the variant's tag)"));
static_assert(mentions(
    schemacpp::supported_value_diagnostic<FieldCollision>(),
    R"(has members user_id and handle that both map to the JSON key "userId")"));
static_assert(mentions(
    schemacpp::supported_value_diagnostic<FlatCollision>(),
    R"(has members left.id and right.name that both map to the JSON key "legacy")"));
static_assert(mentions(schemacpp::tools_diagnostic<^^bad_add>(),
                       R"(which both map to the JSON key "count")"));
static_assert(schemacpp::keys_v<User> ==
                  std::array<std::string_view, 3>{"quota", "userId", "username"} &&
              schemacpp::fields_v<User>.size() == 3);
static_assert(mentions(schemacpp::schema_v<User>, "username") &&
              !mentions(schemacpp::schema_v<User>, "userName") &&
              !mentions(schemacpp::input_schema_v<Account>, "group") &&
              !mentions(schemacpp::schema_v<schemacpp::patch_t<User>>, "login"));
} // namespace alias_cases

TEST_CASE(
    "aliases map legacy input keys, reject conflicts and work in patches and tools") {
  using namespace alias_cases;
  for (const auto text :
       {R"({"username":"Ada","userId":1})", R"({"userName":"Ada","old-id":1})",
        R"({"login":"Ada","userId":1})"}) {
    const auto view = schemacpp::JsonView::parse(text).value();
    for (const auto& user :
         {schemacpp::decode<User>(text), schemacpp::decode<User>(view)}) {
      REQUIRE(user);
      CHECK(schemacpp::encode(*user)->text ==
            R"({"quota":5,"userId":1,"username":"Ada"})");
      std::vector<std::string_view> keys;
      schemacpp::for_each_key_value(
          *user, [&](std::string_view key, const auto&) { keys.push_back(key); });
      CHECK(keys == std::vector<std::string_view>{"username", "userId", "quota"});
    }
  }
  CHECK(
      schemacpp::encode(schemacpp::decode<Account>(
                            R"({"ignored":1,"group":2,"userName":"Ada","old-id":null})")
                            .value())
          ->text == R"({"quota":5,"team":2,"username":"Ada"})");
  CHECK(schemacpp::decode<User>(R"({"login":"Ada","ignored":1})")
            .error()
            .issues[0]
            .unknown_key == "ignored");

  for (const auto text :
       {R"({"username":"Ada","login":"Ada"})", R"({"login":"Ada","username":"Ada"})",
        R"({"userName":"Ada","login":42})", R"({"login":42,"userName":"Ada"})",
        R"({"login":"Ada","quota":1,"old/quota":0})"}) {
    const auto view = schemacpp::JsonView::parse(text).value();
    int recovered = 0;
    const auto rec = [&](const schemacpp::Error&) { ++recovered; };
    for (const auto& result : {schemacpp::decode<User>(text, {}, rec),
                               schemacpp::decode<User>(view, {}, rec)}) {
      REQUIRE_FALSE(result);
      REQUIRE(result.error().issues.size() == 1);
      CHECK(result.error().issues[0].kind == schemacpp::IssueKind::conflicting_member);
      CHECK(result.error().model_message == result.error().message);
    }
    CHECK(recovered == 0);
  }
  const auto ambiguous =
      schemacpp::decode<Account>(R"({"team":1,"group":2,"login":"Ada"})");
  CHECK(schemacpp::json_pointer(ambiguous.error().issues[0].path) == "/team");
  CHECK(ambiguous.error().issues[0].reason ==
        R"(cannot be supplied with "group" because both name the same field)");
  CHECK(schemacpp::decode<User>(R"({"login":"One","login":"Two"})")->username == "Two");
  CHECK(schemacpp::decode<User>(R"({"login":"One","login":"Two"})",
                                {.reject_duplicate_keys = true})
            .error()
            .issues[0]
            .kind == schemacpp::IssueKind::invalid_json);
}

TEST_CASE("aliases report supplied keys on error and work in patches and tools") {
  using namespace alias_cases;
  CHECK(schemacpp::decode<User>("{}").error().message ==
        "$.username is a required member");
  CHECK(schemacpp::json_pointer(
            schemacpp::decode<Envelope>(R"({"user":{"userName":"Al"}})")
                .error()
                .issues[0]
                .path) == "/user/userName");
  CHECK(schemacpp::json_pointer(
            schemacpp::decode<User>(R"({"login":null})").error().issues[0].path) ==
        "/login");
  std::vector<schemacpp::Error> recoveries{};
  const auto fallback = schemacpp::decode<User>(
      R"({"login":"Ada","old/quota":0})", {},
      [&](const schemacpp::Error& error) { recoveries.push_back(error); });
  REQUIRE(fallback);
  CHECK(fallback->quota == 5);
  REQUIRE(recoveries.size() == 1);
  CHECK(schemacpp::json_pointer(recoveries[0].issues[0].path) == "/old~1quota");

  using Update = schemacpp::patch_t<Account>;
  const auto patch =
      schemacpp::decode<Update>(R"({"group":3,"old-id":null,"login":"Eve"})");
  REQUIRE(patch);
  CHECK(schemacpp::encode(*patch)->text ==
        R"({"team":3,"userId":null,"username":"Eve"})");
  CHECK_FALSE(schemacpp::decode<Update>(R"({"team":1,"group":2})"));
  const auto tools = schemacpp::bind<^^alias_cases::login>();
  CHECK_FALSE(tools[0].input_schema.text.contains("login"));
  const schemacpp::Json input{.text = R"({"login":"Ada"})"};
  CHECK(tools[0].invoke(input)->text == R"("Ada")");
  CHECK(tools[0].invoke(schemacpp::JsonView::parse(input).value())->text == R"("Ada")");
  CHECK(tools[0]
            .invoke(schemacpp::Json{.text = R"({"username":"Ada","login":"Eve"})"})
            .error()
            .stage == schemacpp::ErrorStage::arguments);
  const auto scalar = schemacpp::bind<^^alias_cases::count>();
  CHECK(scalar[0].invoke(schemacpp::Json{.text = R"({"n":3})"})->text == "3");
  CHECK_FALSE(scalar[0].invoke(schemacpp::Json{.text = R"({"number":2,"n":3})"}));
}

} // namespace
