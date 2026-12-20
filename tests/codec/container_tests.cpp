// Unique arrays, positional arrays and borrowed array views.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <compare>
#include <cstddef>
#include <deque>
#include <flat_map>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace containers {

using Ordered = std::set<int>;
using Hashed = std::unordered_set<int>;
using Pair = std::pair<int, std::string>;
using Tuple = std::tuple<int, std::string>;
using Flat = std::flat_map<std::string, Pair>;
using Choice = std::variant<Hashed, Flat>;

template <typename Set> struct Limits {
  [[= schemacpp::items{.min = 1, .max = 2}]] std::optional<Set> ids;
};

struct Score {
  [[= schemacpp::range{.min = 1}]] int points;
};

struct ByPoints {
  bool operator()(const Score& left, const Score& right) const {
    return left.points > right.points;
  }
};

struct Defaults {
  Pair label{1, "one"};
  Flat entries{{"z", {2, "two"}}, {"a", {1, "one"}}};
};

struct Node {
  std::vector<std::pair<std::string, Node>> children;
};
struct Infinite {
  std::tuple<int, std::indirect<Infinite>> next;
};

template <typename T> struct Tree {
  T data;
  std::vector<Tree> children;
};

struct Fixed {
  [[= schemacpp::items{.min = 1}]] Tuple value;
};
struct Override {
  [[= schemacpp::keyword{"uniqueItems", "false"}]] Hashed values;
};
struct OverridePositions {
  [[= schemacpp::keyword{"prefixItems", "[]"}]] std::optional<Pair> value;
};
struct Borrowed {
  std::span<const std::string_view> names;
};

static_assert(schemacpp::SupportedValue<Choice>);
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<Ordered, Pair>>(),
             "that share the JSON kind array"));
static_assert(mentions(schemacpp::decodable_diagnostic<std::span<const int>>(),
                       "is an encode-only borrowed span"));
static_assert(mentions(schemacpp::supported_value_diagnostic<std::tuple<int, char>>(),
                       "[1]: char is a character type"));
static_assert(!schemacpp::SupportedValue<std::variant<Flat, Defaults>> &&
              !schemacpp::SupportedValue<Fixed> &&
              !schemacpp::SupportedValue<Override> &&
              !schemacpp::SupportedValue<OverridePositions> &&
              !schemacpp::Decodable<Infinite> && schemacpp::Encodable<Borrowed> &&
              schemacpp::Encodable<std::span<int, 2>> &&
              !schemacpp::SupportedValue<std::span<int>> &&
              !schemacpp::Decodable<std::span<int>> &&
              !schemacpp::SupportedValue<std::span<const int>> &&
              !schemacpp::Decodable<std::span<const int, 3>> &&
              !schemacpp::Decodable<Borrowed>);
static_assert(schemacpp::schema_v<Ordered> ==
              R"({"items":{"type":"integer"},"type":"array","uniqueItems":true})");
static_assert(schemacpp::schema_v<Hashed> == schemacpp::schema_v<Ordered>);
static_assert(
    schemacpp::schema_v<Pair> ==
    R"({"items":false,"maxItems":2,"minItems":2,"prefixItems":[{"type":"integer"},{"type":"string"}],"type":"array"})");
static_assert(schemacpp::schema_v<Tuple> == schemacpp::schema_v<Pair>);
static_assert(schemacpp::schema_v<std::tuple<>> ==
              R"({"items":false,"maxItems":0,"minItems":0,"type":"array"})");

template <typename Set> void check_set() {
  const auto decoded = schemacpp::decode<Set>("[10,3,-2]");
  REQUIRE(decoded);
  CHECK(*decoded == Set{-2, 3, 10});
  const auto encoded = schemacpp::encode(*decoded);
  REQUIRE(encoded);
  CHECK(encoded->text == "[-2,3,10]");
  CHECK(schemacpp::encode_verbatim(*decoded)->text == encoded->text);
  const auto duplicate = schemacpp::decode<Set>("[1,2,1,2]");
  REQUIRE_FALSE(duplicate);
  REQUIRE(duplicate.error().issues.size() == 2);
  const auto& issue = duplicate.error().issues.front();
  CHECK(issue.kind == schemacpp::IssueKind::violated_constraint);
  CHECK(schemacpp::json_path(issue.path) == "$[2]");
  CHECK(schemacpp::json_path(duplicate.error().issues.back().path) == "$[3]");
  const auto coerced = schemacpp::decode<Set>(R"([1,"1"])", {.coerce_scalars = true});
  REQUIRE_FALSE(coerced);
  CHECK(coerced.error().message == "$[1] duplicates an earlier item");
  using Model = Limits<Set>;
  CHECK(schemacpp::schema_v<Model>.contains(R"("maxItems":2,"minItems":1)"));
  CHECK(schemacpp::decode<Model>(R"({"ids":null})"));
  CHECK(schemacpp::decode<Model>(R"({"ids":[1,2]})"));
  CHECK_FALSE(schemacpp::decode<Model>(R"({"ids":[]})"));
  const auto large = schemacpp::decode<Model>(R"({"ids":[3,2,1]})");
  const auto invalid = schemacpp::validate(Model{.ids = Set{1, 2, 3}});
  REQUIRE_FALSE(large);
  REQUIRE_FALSE(invalid);
  CHECK(large.error().issues == invalid.error().issues);
}

} // namespace containers

TEST_CASE("flat maps need addressable bool storage") {
  using Packed = std::flat_map<std::string, bool>;
  struct Invalid {
    [[= schemacpp::extra]] Packed flags{};
  };
  static_assert(!schemacpp::Encodable<Packed>);
  static_assert(!schemacpp::Decodable<Packed>);
  static_assert(!schemacpp::SupportedValue<Invalid>);
  static_assert(
      mentions(schemacpp::supported_value_diagnostic<Invalid>(), "std::vector<bool>"));

  using Flags = std::flat_map<std::string, bool, std::greater<>,
                              std::vector<std::string>, std::deque<bool>>;
  struct Options {
    [[= schemacpp::extra]] Flags flags{};
  };
  constexpr std::string_view text = R"({"a":true,"b":false,"c":true})";
  const auto flags = schemacpp::decode<Flags>(text);
  REQUIRE(flags);
  CHECK(schemacpp::encode(*flags)->text == text);
  const auto options = schemacpp::decode<Options>(text);
  REQUIRE(options);
  CHECK(schemacpp::encode(*options)->text == text);
}

TEST_CASE("set arrays are unique on input and sorted independently of storage") {
  using namespace containers;
  check_set<Ordered>();
  check_set<Hashed>();
  check_set<std::set<int, std::greater<>>>();
  const auto strings = schemacpp::encode(std::unordered_set<std::string>{"z", "a"});
  REQUIRE(strings);
  CHECK(strings->text == R"(["a","z"])");
  const auto reals = schemacpp::encode(std::unordered_set<double>{10.5, -2.0, 1.5});
  REQUIRE(reals);
  CHECK(reals->text == "[-2,1.5,10.5]");
  using Scores = std::set<Score, ByPoints>;
  const auto scores = schemacpp::encode(Scores{{2}, {1}});
  REQUIRE(scores);
  CHECK(scores->text == R"([{"points":1},{"points":2}])");
  CHECK_FALSE(schemacpp::validate(Scores{{0}}));
  const auto invalid = schemacpp::decode<Scores>(R"([{"points":1},{"points":0}])");
  REQUIRE_FALSE(invalid);
  CHECK(schemacpp::json_path(invalid.error().issues[0].path) == "$[1].points");
}

struct SignedZeros {
  bool operator()(const double left, const double right) const {
    return std::strong_order(left, right) < 0;
  }
};

TEST_CASE("signed zeros are one set item on input and output, as uniqueItems says") {
  const auto expect_repeat = [](const auto& decoded) {
    REQUIRE_FALSE(decoded);
    CHECK(decoded.error().message == "$[1] duplicates an earlier item");
  };
  using Distinct = std::set<double, SignedZeros>;
  expect_repeat(schemacpp::decode<Distinct>("[-0,0]"));
  expect_repeat(schemacpp::decode<Distinct>("[0,-0.0]"));
  expect_repeat(schemacpp::decode<std::set<double>>("[-0,0]"));
  expect_repeat(schemacpp::decode<std::unordered_set<double>>("[0,-0]"));
  const auto negative = schemacpp::decode<Distinct>("[-0,1]");
  REQUIRE(negative);
  CHECK(schemacpp::encode(*negative)->text == "[-0,1]");
  const auto both = schemacpp::encode(Distinct{-0.0, 0.0});
  REQUIRE_FALSE(both);
  CHECK(both.error().message == "$[1] duplicates an earlier encoded item");
}

TEST_CASE("tuples and pairs preserve positions and report each invalid index") {
  using namespace containers;
  const auto pair = schemacpp::decode<Pair>(R"([1,"a"])");
  REQUIRE(pair);
  CHECK(*pair == Pair{1, "a"});
  CHECK(schemacpp::encode(*pair)->text == R"([1,"a"])");
  const auto coerced =
      schemacpp::decode<Tuple>(R"("[2,\"two\"]")", {.coerce_structures = true});
  REQUIRE(coerced);
  CHECK(*coerced == Tuple{2, "two"});
  CHECK(schemacpp::decode<std::tuple<>>("[]"));
  CHECK(schemacpp::encode(std::tuple<>{})->text == "[]");
  for (const auto* wrong : {"[]", "[1]", "[1,2,3]"}) {
    const auto invalid = schemacpp::decode<Tuple>(wrong);
    REQUIRE_FALSE(invalid);
    CHECK(invalid.error().issues[0].kind == schemacpp::IssueKind::wrong_size);
  }
  using Row = std::tuple<Score, bool, std::optional<Score>>;
  const auto decoded = schemacpp::decode<Row>(R"([{"points":0},true,{"points":-1}])");
  const auto invalid = schemacpp::validate(Row{Score{0}, true, Score{-1}});
  REQUIRE_FALSE(decoded);
  REQUIRE_FALSE(invalid);
  CHECK(decoded.error().issues == invalid.error().issues);
  REQUIRE(invalid.error().issues.size() == 2);
  CHECK(schemacpp::json_path(invalid.error().issues[0].path) == "$[0].points");
  CHECK(schemacpp::json_path(invalid.error().issues[1].path) == "$[2].points");
  const auto bad =
      schemacpp::encode(std::pair{false, std::numeric_limits<double>::infinity()});
  REQUIRE_FALSE(bad);
  CHECK(bad.error().message == "$[1] must be finite");
}

TEST_CASE("span encoding handles fixed and dynamic extents and output aliases") {
  std::array<int, 2> source{2, 3};
  CHECK(schemacpp::encode(std::span{source})->text == "[2,3]");
  CHECK(schemacpp::encode(std::span<const int>{source})->text == "[2,3]");
  CHECK(schemacpp::encode(std::span<int>{})->text == "[]");
  std::string output(64, 'x');
  const std::array<std::string_view, 1> items{output};
  const auto expected = output + R"([{"names":[")" + output + R"("]},true])";
  REQUIRE(schemacpp::encode_into(std::pair{containers::Borrowed{items}, true}, output));
  CHECK(output == expected);
}

TEST_CASE(
    "positional and unique arrays compose with defaults, variants and recursion") {
  using namespace containers;
  const auto map = schemacpp::decode<Choice>(R"({"z":[1,"a"]})");
  REQUIRE(map);
  CHECK(std::holds_alternative<Flat>(*map));
  const auto set = schemacpp::decode<Choice>("[9,2]");
  REQUIRE(set);
  CHECK(schemacpp::encode(*set)->text == "[2,9]");
  CHECK(schemacpp::schema_v<Defaults>.contains(R"("default":[1,"one"])"));
  CHECK(schemacpp::schema_v<Defaults>.contains(
      R"("default":{"a":[1,"one"],"z":[2,"two"]})"));
  constexpr std::string_view input = R"({"children":[["child",{"children":[]}]]})";
  const auto tree = schemacpp::decode<Node>(input);
  REQUIRE(tree);
  CHECK(schemacpp::encode(*tree)->text == input);
  CHECK(schemacpp::schema_v<Node>.contains(R"("$ref":"#")"));
  using Twins = std::tuple<Score, Score>;
  CHECK(schemacpp::schema_v<Twins, schemacpp::SchemaMode::compact>.contains(
      R"("prefixItems":[{"$ref":"#/$defs/0"},{"$ref":"#/$defs/0"}])"));
  using Trees =
      std::tuple<Tree<Pair>, Tree<Tuple>, Tree<Ordered>, Tree<Hashed>, Tree<Flat>>;
  const auto schema = schemacpp::schema_v<Trees>;
  CHECK(schema.contains("#/$defs/containers.Tree-pair-int32-string"));
  CHECK(schema.contains("#/$defs/containers.Tree-tuple-int32-string"));
  CHECK(schema.contains("#/$defs/containers.Tree-set-int32"));
  CHECK(schema.contains("#/$defs/containers.Tree-unordered_set-int32"));
  CHECK(schema.contains("#/$defs/containers.Tree-flat_map-string-pair-int32-string"));
}

namespace containers {

struct Token {
  explicit Token(int number) : value(number) {}
  Token(Token&&) = default;
  Token& operator=(Token&&) = default;
  auto operator<=>(const Token&) const = default;
  int value;
};

} // namespace containers

template <> struct schemacpp::adapter<containers::Token> {
  using wire_type = int;
  static schemacpp::Result<containers::Token> from_wire(int value) {
    return containers::Token{value};
  }
  static schemacpp::Result<int> to_wire(const containers::Token& token) {
    return token.value % 10;
  }
};

namespace containers {

using Tokens = std::tuple<Token, std::pair<std::string, Token>>;
static_assert(!std::is_default_constructible_v<Token>);
static_assert(!std::is_copy_constructible_v<Token>);
static_assert(schemacpp::SupportedValue<Tokens>);

[[= schemacpp::tool{"Take tokens"}]] void take(Tokens tokens);
[[= schemacpp::tool{"View tokens"}]] void borrow(std::span<int> tokens = {});

struct TokenHash {
  std::size_t operator()(const Token& token) const {
    return std::hash<int>{}(token.value);
  }
};

} // namespace containers

TEST_CASE("sets and tuples move non-default-constructible adapter results into place") {
  using namespace containers;
  const auto tokens = schemacpp::decode<Tokens>(R"([1,["two",2]])");
  REQUIRE(tokens);
  CHECK(std::get<1>(*tokens).second.value == 2);
  CHECK(schemacpp::encode_checked(*tokens)->text == R"([1,["two",2]])");
  const auto ids = schemacpp::decode<std::set<Token>>("[2,1]");
  REQUIRE(ids);
  CHECK(schemacpp::encode_checked(*ids)->text == "[1,2]");
  const auto collision = schemacpp::decode<std::set<Token>>("[1,11]");
  REQUIRE(collision);
  const auto invalid = schemacpp::encode(*collision);
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().message == "$[1] duplicates an earlier encoded item");
  std::unordered_set<Token, TokenHash> duplicates;
  duplicates.emplace(11);
  duplicates.emplace(1);
  std::string output = "prefix";
  CHECK_FALSE(schemacpp::encode_into(duplicates, output));
  CHECK(output == "prefix");
  CHECK_FALSE(schemacpp::encode_verbatim(duplicates));
  CHECK(schemacpp::tools_diagnostic<^^take>().contains("default-constructible"));
  CHECK(schemacpp::tools_diagnostic<^^borrow>().contains("encode-only borrowed span"));
}
