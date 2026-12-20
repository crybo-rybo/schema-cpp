// Protocol constants and bounded, string-keyed metadata.
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <flat_map>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace protocol {

using scrydantic::literal;
using Version = literal<"2.0">;
using Revision = literal<2>;
using Enabled = literal<true>;

struct Request {
  Version jsonrpc;
  Revision revision{};
  Enabled enabled{};
};

static_assert(Version::value == "2.0");
static_assert(Revision::value == 2);
static_assert(Enabled::value);
static_assert(scrydantic::schema_v<Version> == R"({"const":"2.0","type":"string"})");
static_assert(scrydantic::schema_v<Revision> == R"({"const":2,"type":"integer"})");
static_assert(scrydantic::schema_v<Enabled> == R"({"const":true,"type":"boolean"})");
static_assert(
    scrydantic::schema_v<Request> ==
    R"({"additionalProperties":false,"properties":{"enabled":{"const":true,"default":true,"type":"boolean"},"jsonrpc":{"const":"2.0","type":"string"},"revision":{"const":2,"default":2,"type":"integer"}},"required":["jsonrpc"],"type":"object"})");
static_assert(!scrydantic::SupportedValue<std::variant<Version, std::string>>);

[[= scrydantic::tool{"Check the request"}]] inline Enabled check(Request) { return {}; }

template <typename Map> struct Labels {
  [[= scrydantic::properties{.min = 1, .max = 2}]] Map labels;
};

using Ordered = std::map<std::string, int>;
using Hashed = std::unordered_map<std::string, int>;
using Flat = std::flat_map<std::string, int, std::greater<>>;

struct Defaults {
  [[= scrydantic::properties{.min = 1}]] Flat labels{{"z", 3}, {"a", 1}};
};
struct Filter {
  [[= scrydantic::properties{.max = 0}]] std::optional<Ordered> extra;
};
struct[[= scrydantic::transparent]] Empty {
  [[= scrydantic::properties{.max = 0}]] Ordered entries;
};

static_assert(
    scrydantic::schema_v<Labels<Ordered>> ==
    R"({"additionalProperties":false,"properties":{"labels":{"additionalProperties":{"type":"integer"},"maxProperties":2,"minProperties":1,"type":"object"}},"required":["labels"],"type":"object"})");
static_assert(scrydantic::schema_v<Labels<Hashed>> ==
              scrydantic::schema_v<Labels<Ordered>>);
static_assert(scrydantic::schema_v<Labels<Flat>> ==
              scrydantic::schema_v<Labels<Ordered>>);

template <typename T> void constant_round_trip(const std::string_view expected) {
  const auto encoded = scrydantic::encode(T{});
  REQUIRE(encoded);
  CHECK(encoded->text == expected);
  CHECK(scrydantic::decode<T>(expected));
  CHECK(scrydantic::validate(T{}));
}

template <typename Map> void check_map() {
  using Model = Labels<Map>;
  const auto decoded = scrydantic::decode<Model>(R"({"labels":{"z":2,"a":1}})");
  REQUIRE(decoded);
  const auto encoded = scrydantic::encode(*decoded);
  REQUIRE(encoded);
  CHECK(encoded->text == R"({"labels":{"a":1,"z":2}})");
  CHECK(scrydantic::validate(*decoded));

  const auto missing = scrydantic::decode<Model>(R"({"labels":{}})");
  REQUIRE_FALSE(missing);
  CHECK(missing.error().message == "$.labels must have at least 1 property");
  CHECK_FALSE(scrydantic::validate(Model{}));

  // A size violation takes precedence over malformed entries.
  const auto too_many =
      scrydantic::decode<Model>(R"({"labels":{"a":false,"b":false,"c":false}})");
  REQUIRE_FALSE(too_many);
  REQUIRE(too_many.error().issues.size() == 1);
  CHECK(too_many.error().issues[0].kind == scrydantic::IssueKind::violated_constraint);
  CHECK(too_many.error().message == "$.labels must have at most 2 properties");
  const auto typed =
      scrydantic::validate(Model{.labels = {{"a", 1}, {"b", 2}, {"c", 3}}});
  REQUIRE_FALSE(typed);
  CHECK(typed.error().issues == too_many.error().issues);
}

} // namespace protocol

TEST_CASE("literals are constants at roots, inside variants, and in tool contracts") {
  using namespace protocol;
  constant_round_trip<Version>(R"("2.0")");
  constant_round_trip<Revision>("2");
  constant_round_trip<Enabled>("true");
  constant_round_trip<literal<false>>("false");
  constant_round_trip<literal<"">>(R"("")");
  constant_round_trip<literal<"a\n\"b">>(R"("a\n\"b")");
  constant_round_trip<literal<std::numeric_limits<std::int64_t>::min()>>(
      "-9223372036854775808");
  constant_round_trip<literal<std::numeric_limits<std::uint64_t>::max()>>(
      "18446744073709551615");
  CHECK_FALSE(scrydantic::decode<Revision>("3"));
  CHECK_FALSE(scrydantic::decode<Enabled>("false"));
  CHECK_FALSE(scrydantic::decode<Enabled>("1"));
  CHECK_FALSE(scrydantic::decode<Version>("2"));
  using Choice = std::variant<Enabled, Revision, Version>;
  CHECK(scrydantic::decode<Choice>(R"("2.0")"));
  CHECK(scrydantic::decode<Choice>("2"));
  CHECK(scrydantic::decode<Choice>("true"));
  CHECK_FALSE(scrydantic::decode<Choice>("1"));

  const auto tools = scrydantic::bind<^^protocol::check>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text == scrydantic::schema_v<Request>);
  REQUIRE(tools[0].output_schema);
  CHECK(tools[0].output_schema->text == scrydantic::schema_v<Enabled>);
  const auto accepted = tools[0].invoke(R"({"jsonrpc":"2.0"})");
  REQUIRE(accepted);
  CHECK(accepted->text == "true");
  const auto rejected = tools[0].invoke(R"({"jsonrpc":"1.0"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == R"($.jsonrpc must equal "2.0")");
  REQUIRE(rejected.error().issues.size() == 1);
  CHECK(rejected.error().issues[0].kind == scrydantic::IssueKind::violated_constraint);
  CHECK_FALSE(scrydantic::decode<scrydantic::patch_t<Request>>(R"({"revision":3})"));
  CHECK(scrydantic::decode<scrydantic::patch_t<Request>>(R"({"revision":2})"));
}

TEST_CASE("property counts bound maps and reject excessive inputs before entries") {
  using namespace protocol;
  check_map<Ordered>();
  check_map<Hashed>();
  check_map<Flat>();
  CHECK(scrydantic::decode<Filter>(R"({"extra":null})"));
  CHECK(scrydantic::decode<Filter>(R"({"extra":{}})"));
  const auto bad = scrydantic::decode<Filter>(R"({"extra":{"x":false}})");
  REQUIRE_FALSE(bad);
  CHECK(bad.error().message == "$.extra must have at most 0 properties");
  const auto empty = scrydantic::decode<Empty>(R"({"x":false})");
  REQUIRE_FALSE(empty);
  CHECK(empty.error().message == "$ must have at most 0 properties");
  using Patch = scrydantic::patch_t<Labels<Ordered>>;
  CHECK(scrydantic::decode<Patch>("{}"));
  CHECK_FALSE(scrydantic::decode<Patch>(R"({"labels":{}})"));
  CHECK(scrydantic::decode<Patch>(R"({"labels":{"x":1}})"));
  CHECK(scrydantic::schema_v<Defaults>.contains(R"("default":{"a":1,"z":3})"));
}

TEST_CASE("flat map validation visits mapped values in canonical key order") {
  struct Score {
    [[= scrydantic::range{.min = 1}]] int count;
  };
  using Scores = std::flat_map<std::string, Score, std::greater<>>;
  const auto checked = scrydantic::validate(Scores{{"z", {0}}, {"a", {0}}});
  REQUIRE_FALSE(checked);
  REQUIRE(checked.error().issues.size() == 2);
  CHECK(scrydantic::json_path(checked.error().issues.front().path) == "$.a.count");
  CHECK(scrydantic::json_path(checked.error().issues.back().path) == "$.z.count");
  const auto decoded =
      scrydantic::decode<Scores>(R"({"z":{"count":0},"a":{"count":0}})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues == checked.error().issues);
}

TEST_CASE("property limits follow coercion, duplicate-key and recovery policies") {
  using namespace protocol;
  using Bounded = Labels<Ordered>;
  constexpr auto options = scrydantic::DecodeOptions{.coerce_structures = true};
  const auto large = scrydantic::decode<Bounded>(
      R"({"labels":"{\"a\":false,\"b\":false,\"c\":false}"})", options);
  REQUIRE_FALSE(large);
  CHECK(large.error().message == "$.labels must have at most 2 properties");
  const auto input = R"({"labels":{"a":1,"a":2,"b":3}})";
  const auto last = scrydantic::decode<Bounded>(input);
  REQUIRE(last);
  CHECK(last->labels.at("a") == 2);
  CHECK_FALSE(scrydantic::decode<Bounded>(input, {.reject_duplicate_keys = true}));
  struct Fallback {
    [[ = scrydantic::properties{.max = 1},
       = scrydantic::default_on_error ]] Ordered labels{{"default", 0}};
  };
  const auto recovered =
      scrydantic::decode<Fallback>(input, {.validate_defaults = true});
  REQUIRE(recovered);
  CHECK(recovered->labels == Ordered{{"default", 0}});
}

namespace protocol {

struct Override {
  [[= scrydantic::keyword{"maxProperties", "4"}]] Ordered values;
};
struct WrongKind {
  [[= scrydantic::properties{.max = 1}]] std::vector<int> values;
};
struct Duplicate {
  [[ = scrydantic::properties{.max = 1},
     = scrydantic::properties{.min = 1} ]] Flat values;
};

static_assert(!scrydantic::SupportedValue<Override>);
static_assert(!scrydantic::Decodable<WrongKind>);
static_assert(!scrydantic::SupportedValue<Duplicate>);

[[= scrydantic::tool{"Apply labels"}]] inline Revision
    assign([[= scrydantic::properties{.max = 1}]] Ordered labels) {
  static_cast<void>(labels);
  return {};
}

} // namespace protocol

TEST_CASE("a map parameter states and enforces maxProperties") {
  const auto tools = scrydantic::bind<^^protocol::assign>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text.contains(R"("maxProperties":1)"));
  CHECK(tools[0].invoke(R"({"labels":{}})"));
  const auto rejected = tools[0].invoke(R"({"labels":{"a":1,"b":2}})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$.labels must have at most 1 property");
}
