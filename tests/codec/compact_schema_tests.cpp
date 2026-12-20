// Acyclic schemas must describe the same model after resolving local references.
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <map>
#include <optional>
#include <scrydantic/codec.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace compact_schema {

using scrydantic::JsonKind;
using scrydantic::JsonView;
using scrydantic::SchemaMode::compact;

struct Leaf {
  std::string text;
  int id;
};

template <typename T> struct Repeated {
  T first;
  T second;
};

using Level1 = Repeated<Leaf>;
using Level3 = Repeated<Repeated<Level1>>;
using Level7 = Repeated<Repeated<Repeated<Repeated<Level3>>>>;

// The full inline schema at depth seven exceeds GCC 16.2's default constexpr limit.
static_assert(scrydantic::schema_v<Level7, compact>.size() < 2000);
static_assert(scrydantic::schema_v<Leaf, compact> == scrydantic::schema_v<Leaf>);
static_assert(scrydantic::schema_v<std::vector<Leaf>, compact> ==
              scrydantic::schema_v<std::vector<Leaf>>);
static_assert(scrydantic::input_schema_v<Level1, compact> ==
              scrydantic::schema_v<Level1, compact>);

struct[[ = scrydantic::description{"A person"}, = scrydantic::title{"Person"} ]]
    Person {
  [[= scrydantic::length{.min = 1}]] std::string name;
  int age{18};
};

struct Contact {
  [[
    = scrydantic::name{"contact"},
    = scrydantic::description{"Emergency contact"}
  ]] Person primary;
};

struct Team {
  [[= scrydantic::flatten]] Contact details;
  [[= scrydantic::title{"Captain"}]] std::optional<Person> lead;
  [[= scrydantic::items{.max = 5}]] std::vector<Person> members;
  std::map<std::string, Person> roles;
  Person reserve{.name = "Ann"};
};

struct[[= scrydantic::tag{"red"}]] Red {
  int level;
};
struct[[= scrydantic::tag{"blue"}]] Blue {};
using Color = std::variant<Red, Blue>;

struct Paint {
  Repeated<Red> reds;
  Repeated<Color> colors;
};

// Both integer specializations map to the same recursive name on LP64.
template <typename T> struct Box {
  T value;
};

template <> struct Box<long long> {
  std::string label;
};

struct Crates {
  Repeated<Box<long>> left;
  Repeated<Box<long long>> right;
};

struct Defaults {
  Leaf required;
  Leaf preferred{.text = "Ann", .id = 3};
};

static_assert(scrydantic::schema_v<Defaults, compact>.contains(
    R"("default":{"id":3,"text":"Ann"})"));

struct Tree {
  std::vector<Tree> children;
  Leaf first;
  Leaf last;
};

struct Custom {
  [[= scrydantic::keyword_string{"$id", "relative"}]] Leaf one;
  Leaf two;
};

struct[[= scrydantic::transparent]] ScopedLeaf {
  [[= scrydantic::keyword_string{"$id", "scoped"}]] Leaf value;
};

static_assert(scrydantic::schema_v<Custom, compact> == scrydantic::schema_v<Custom>);
static_assert(scrydantic::schema_v<Repeated<ScopedLeaf>, compact> ==
              scrydantic::schema_v<Repeated<ScopedLeaf>>);

// Expand only the references the generator writes in the acyclic fixtures here.
// Merge any sibling metadata before comparing the canonical object bytes.
[[nodiscard]] std::string expanded(const JsonView& value, const JsonView& definitions,
                                   const std::size_t depth = 0) {
  REQUIRE(depth < 64);
  if (value.kind() == JsonKind::array) {
    std::string items{"["};
    for (std::size_t i = 0; i < value.size(); ++i) {
      if (i != 0) {
        items += ',';
      }
      items += expanded(*value.at(i), definitions, depth + 1);
    }
    return items + ']';
  }
  if (value.kind() != JsonKind::object) {
    return value.to_json().text;
  }
  std::map<std::string, scrydantic::Json> fields;
  const auto add = [&](const JsonView& object) {
    for (std::size_t i = 0; i < object.size(); ++i) {
      const auto key = *object.key_at(i);
      if (key != "$ref" && key != "$defs") {
        CHECK_FALSE(fields.contains(std::string{key}));
        fields[std::string{key}].text =
            expanded(*object.value_at(i), definitions, depth + 1);
      }
    }
  };
  if (const auto ref = value.find("$ref")) {
    constexpr std::string_view prefix{"#/$defs/"};
    REQUIRE(ref->string());
    REQUIRE(ref->string()->starts_with(prefix));
    const auto target = definitions.find(ref->string()->substr(prefix.size()));
    REQUIRE(target);
    add(*target);
  }
  add(value);
  const auto encoded = scrydantic::encode_verbatim(fields);
  REQUIRE(encoded);
  return encoded->text;
}

template <typename Model> void check_equivalent() {
  constexpr auto text = scrydantic::schema_v<Model, compact>;
  constexpr auto inlined = scrydantic::schema_v<Model>;
  REQUIRE(text.size() < inlined.size());
  const auto schema = JsonView::parse(text);
  REQUIRE(schema);
  CHECK(schema->to_json().text == text);
  const auto definitions = schema->find("$defs");
  REQUIRE(definitions);
  CHECK(expanded(*schema, *definitions) == inlined);
}

} // namespace compact_schema

TEST_CASE("compact schemas share repeated aggregates and preserve their meaning") {
  using namespace compact_schema;
  SECTION("the smallest object still saves space") {
    check_equivalent<Repeated<Blue>>();
  }
  SECTION("nested repetitions") {
    check_equivalent<Level3>();
    const auto deep = JsonView::parse(scrydantic::schema_v<Level7, compact>);
    REQUIRE(deep);
    REQUIRE(deep->find("$defs"));
    CHECK(deep->find("$defs")->size() == 7);
  }
  SECTION("flattened, renamed, constrained and defaulted uses") {
    check_equivalent<Team>();
    check_equivalent<Defaults>();
  }
  SECTION("tagged and plain uses are distinct") { check_equivalent<Paint>(); }
  SECTION("same-width integer template arguments never collide") {
    check_equivalent<Crates>();
  }
}

TEST_CASE("compact schemas preserve recursive roots and nested definitions") {
  using namespace compact_schema;
  constexpr auto root = scrydantic::schema_v<Tree, compact>;
  CHECK(root.contains(R"("children":{"items":{"$ref":"#"})"));
  CHECK(root.contains(R"("first":{"$ref":"#/$defs/0"})"));
  constexpr auto forest = scrydantic::schema_v<std::vector<Tree>, compact>;
  CHECK(forest.contains(R"("items":{"$ref":"#/$defs/compact_schema.Tree"})"));
  CHECK(forest.contains(R"("last":{"$ref":"#/$defs/0"})"));
  const auto parsed = JsonView::parse(forest);
  REQUIRE(parsed);
  CHECK(parsed->to_json().text == forest);
}
