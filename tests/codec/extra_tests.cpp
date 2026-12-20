// Unknown object keys round trip in a single typed extension map.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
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
namespace extension_tests {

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
scrydantic::Status check_limits(const Limits& values);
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

struct Aliased {
  [[ = scrydantic::extra, = scrydantic::alias{"fields"} ]] std::map<std::string, int>
      values;
};

struct Flattened {
  [[ = scrydantic::extra, = scrydantic::flatten ]] Limits limits;
};

struct[[= scrydantic::ignore_unknown]] Ambiguous {
  [[= scrydantic::flatten]] Limits limits;
};

// Aliases name a declared field, so the open schema keeps them out of the
// extension namespace.
struct Renamed {
  [[ = scrydantic::alias{"old"}, = scrydantic::alias{"former"} ]] int id;
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};

struct[[= scrydantic::keyword{"propertyNames", R"({"maxLength":8})"}]] NamedExtra {
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};

struct[[= scrydantic::keyword{"propertyNames", R"({"maxLength":8})"}]] NamedClosed {
  int id;
};

[[= scrydantic::tool{"Store a renamed record"}]] inline int store(Renamed record) {
  return record.id;
}

template <typename Type>
concept HasStore = requires(Type value) { value.unknown; };

static_assert(!scrydantic::SupportedValue<NamedExtra>);
static_assert(scrydantic::SupportedValue<NamedClosed>);
static_assert(
    scrydantic::schema_v<Renamed> ==
    R"({"additionalProperties":{"type":"integer"},"properties":{"id":{"type":"integer"}},"propertyNames":{"not":{"enum":["former","old"]}},"required":["id"],"type":"object"})");
static_assert(scrydantic::schema_v<Renamed, scrydantic::SchemaMode::compact> ==
              scrydantic::schema_v<Renamed>);
static_assert(mentions(scrydantic::schema_v<Event>,
                       R"("propertyNames":{"not":{"enum":["legacy"]}})"));
static_assert(!mentions(scrydantic::schema_v<Record>, "propertyNames"));

static_assert(!scrydantic::SupportedValue<BadKey>);
static_assert(!scrydantic::Decodable<Aliased>);
static_assert(!scrydantic::Encodable<Flattened>);
static_assert(!scrydantic::SupportedValue<Ambiguous>);
static_assert(scrydantic::keys_v<Record> == std::array<std::string_view, 1>{"id"});
static_assert(scrydantic::fields_v<Service>.size() == 1);
static_assert(!HasStore<scrydantic::patch_t<Record>>);
static_assert(
    scrydantic::schema_v<Record> ==
    R"({"additionalProperties":{},"properties":{"id":{"type":"integer"}},"required":["id"],"type":"object"})");
static_assert(
    mentions(scrydantic::input_schema_v<Service>,
             R"("additionalProperties":{"items":{"additionalProperties":false)"));
static_assert(!mentions(scrydantic::schema_v<Service>, "by_name"));
static_assert(mentions(scrydantic::schema_v<Node>,
                       R"("additionalProperties":{"$ref":)"));
static_assert(mentions(scrydantic::schema_v<scrydantic::patch_t<Record>>,
                       R"("additionalProperties":false)"));

TEST_CASE("flat map extensions interleave with declared keys in canonical order") {
  constexpr std::string_view wire = R"({"a":{"amount":1},"id":3,"z":{"amount":2}})";
  auto record = scrydantic::decode<FlatExtra>(wire);
  REQUIRE(record);
  CHECK(record->more.begin()->first == "z");
  CHECK(scrydantic::schema_v<FlatExtra>.contains(
      R"("additionalProperties":{"additionalProperties":false)"));
  CHECK(scrydantic::encode_checked(*record)->text == wire);
  record->more.at("z").amount = 0;
  const auto invalid = scrydantic::validate(*record);
  REQUIRE_FALSE(invalid);
  CHECK(scrydantic::json_path(invalid.error().issues[0].path) == "$.z.amount");
  record->more.emplace("id", Limit{1});
  CHECK_FALSE(scrydantic::encode(*record));
}

TEST_CASE("extra Json values survive a typed edit with their original spelling") {
  constexpr std::string_view wire = R"({"z": [ 2, 1 ], "id":5, "a":{"z":3, "x": 1}})";
  const auto view = scrydantic::JsonView::parse(wire).value();
  auto record = scrydantic::decode<Record>(wire);
  REQUIRE(record);
  CHECK(record->unknown.at("a").text == R"({"z":3, "x": 1})");
  CHECK(record->unknown.at("z").text == "[ 2, 1 ]");
  CHECK(scrydantic::decode<Record>(view)->unknown.at("z").text == "[ 2, 1 ]");
  using Patch = scrydantic::patch_t<Record>;
  CHECK_FALSE(scrydantic::decode<Patch>(R"({"z":4})"));
  const auto patch = scrydantic::decode<Patch>(R"({"id":6})").value();
  REQUIRE(scrydantic::apply_patch(*record, patch));
  CHECK(scrydantic::encode(*record)->text == R"({"a":{"x":1,"z":3},"id":6,"z":[2,1]})");
  CHECK(scrydantic::encode_verbatim(*record)->text ==
        R"({"a":{"z":3, "x": 1},"id":6,"z":[ 2, 1 ]})");
  record->unknown["a"].text = "[bad";
  const auto bad = scrydantic::encode(*record);
  REQUIRE_FALSE(bad);
  CHECK(bad.error().message == "$.a is not valid JSON");
}

TEST_CASE(
    "flattened typed extensions keep object paths and participate in validation") {
  constexpr std::string_view wire =
      R"({"z":[{"amount":3}],"displayName":"api","a":[{"amount":1}]})";
  checks = 0;
  auto service = scrydantic::decode<Service>(wire);
  CHECK(checks == 1);
  REQUIRE(service);
  CHECK(scrydantic::encode(*service)->text ==
        R"({"a":[{"amount":1}],"displayName":"api","z":[{"amount":3}]})");
  service->extensions.by_name["q/r"] = {{.amount = 1}, {.amount = 0}};
  const auto validation = scrydantic::validate(*service);
  REQUIRE_FALSE(validation);
  REQUIRE(validation.error().issues.size() == 1);
  CHECK(scrydantic::json_pointer(validation.error().issues[0].path) ==
        "/q~1r/1/amount");
  const auto invalid = scrydantic::decode<Service>(
      R"({"displayName":"api","q/r":[{"amount":1},{"amount":0}]})");
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().issues == validation.error().issues);
  CHECK_FALSE(scrydantic::encode_checked(*service));
  CHECK_FALSE(scrydantic::apply_patch(*service, scrydantic::patch_t<Service>{}));
  CHECK(checks == 1);
  CHECK_FALSE(scrydantic::decode<Service>(R"({"displayName":0,"x":[]})"));
  CHECK(checks == 2);
}

TEST_CASE("unknown names merge around tags and skipped nulls without shadowing keys") {
  using Tagged = std::variant<Event>;
  auto parsed = scrydantic::decode<Tagged>(R"({"kind":"event","z":2,"a":1,"m":4})");
  REQUIRE(parsed);
  auto& event = std::get<Event>(*parsed);
  CHECK(event.more.size() == 3);
  CHECK(scrydantic::encode(*parsed)->text == R"({"a":1,"kind":"event","m":4,"z":2})");
  for (const auto key : {"name", "legacy", "kind"}) {
    CAPTURE(key);
    event.more.emplace(key, 7);
    std::string buffer{"prefix"};
    const auto status = scrydantic::encode_into(*parsed, buffer);
    REQUIRE_FALSE(status);
    CHECK(status.error().message ==
          "$." + std::string{key} + " conflicts with a declared JSON key");
    CHECK(status.error().model_message.empty());
    CHECK(buffer == "prefix");
    event.more.erase(key);
  }
  event.more.emplace("\xff", 4);
  CHECK_FALSE(scrydantic::encode(*parsed));
}

TEST_CASE("an open schema excludes input aliases from its extension names") {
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

TEST_CASE("an extension-only object has no extra layer of JSON nesting") {
  auto value = scrydantic::decode<Open>(R"({"x":2})");
  REQUIRE(value);
  CHECK(value->values.size() == 1);
  CHECK(scrydantic::encode(*value)->text == R"({"x":2})");
  CHECK(scrydantic::encode(scrydantic::decode<Open>("{}").value())->text == "{}");
  const auto hidden = scrydantic::decode<WithSkip>(R"({"internal":42})");
  REQUIRE(hidden);
  CHECK(hidden->internal == 11);
  CHECK(hidden->values.at("internal") == 42);
  constexpr std::string_view tree = R"({"child":{"value":2},"value":1})";
  const auto node = scrydantic::decode<Node>(tree);
  REQUIRE(node);
  CHECK(scrydantic::encode(*node)->text == tree);
}

TEST_CASE("map comparators cannot silently drop distinct input keys") {
  struct Equivalent {
    bool operator()(std::string_view, std::string_view) const { return false; }
  };
  struct Restricted {
    [[= scrydantic::extra]] std::map<std::string, int, Equivalent> values;
  };
  const auto result = scrydantic::decode<Restricted>(R"({"x":1,"y":2})");
  REQUIRE_FALSE(result);
  REQUIRE(result.error().issues.size() == 1);
  CHECK(result.error().issues[0].kind == scrydantic::IssueKind::conflicting_member);
  CHECK(scrydantic::json_pointer(result.error().issues[0].path) == "/y");
}

TEST_CASE("append alias checks include extension values") {
  struct Borrowed {
    std::string a;
    [[= scrydantic::extra]] std::map<std::string, std::string_view> views;
  };
  std::string output(64, 'x');
  const Borrowed value{.a = std::string(256, 'a'),
                       .views = {{"z", std::string_view{output}.substr(3)}}};
  const auto expected = output + scrydantic::encode(value)->text;
  REQUIRE(scrydantic::encode_verbatim_into(value, output));
  CHECK(output == expected);
}

} // namespace extension_tests
} // namespace
