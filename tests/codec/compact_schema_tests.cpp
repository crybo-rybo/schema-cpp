// Acyclic schemas must describe the same model after resolving local references.
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/codec.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace compact_schema {

using schemacpp::JsonKind;
using schemacpp::JsonView;
using schemacpp::SchemaMode::compact;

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
static_assert(schemacpp::schema_v<Level7, compact>.size() < 2000);
static_assert(schemacpp::schema_v<Leaf, compact> == schemacpp::schema_v<Leaf>);
static_assert(schemacpp::schema_v<std::vector<Leaf>, compact> ==
              schemacpp::schema_v<std::vector<Leaf>>);
// A definition lists its properties in declaration order, as an inline object does.
static_assert(schemacpp::schema_v<Level1, compact> ==
              R"({"$defs":{"0":{"additionalProperties":false,"properties":{)"
              R"("text":{"type":"string"},"id":{"type":"integer"}},)"
              R"("required":["text","id"],"type":"object"}},)"
              R"("additionalProperties":false,"properties":{)"
              R"("first":{"$ref":"#/$defs/0"},"second":{"$ref":"#/$defs/0"}},)"
              R"("required":["first","second"],"type":"object"})");
static_assert(schemacpp::input_schema_v<Level1, compact> ==
              schemacpp::schema_v<Level1, compact>);

struct[[ = schemacpp::description{"A person"}, = schemacpp::title{"Person"} ]] Person {
  [[= schemacpp::length{.min = 1}]] std::string name;
  int age{18};
};

struct Contact {
  [[
    = schemacpp::name{"contact"},
    = schemacpp::description{"Emergency contact"}
  ]] Person primary;
};

struct Team {
  [[= schemacpp::flatten]] Contact details;
  [[= schemacpp::title{"Captain"}]] std::optional<Person> lead;
  [[= schemacpp::items{.max = 5}]] std::vector<Person> members;
  std::map<std::string, Person> roles;
  Person reserve{.name = "Ann"};
};

struct[[= schemacpp::tag{"red"}]] Red {
  int level;
};
struct[[= schemacpp::tag{"blue"}]] Blue {};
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

struct Tree {
  std::vector<Tree> children;
  Leaf first;
  Leaf last;
};

struct Custom {
  [[= schemacpp::keyword_string{"$id", "relative"}]] Leaf one;
  Leaf two;
};

struct[[= schemacpp::transparent]] ScopedLeaf {
  [[= schemacpp::keyword_string{"$id", "scoped"}]] Leaf value;
};

static_assert(schemacpp::schema_v<Custom, compact> == schemacpp::schema_v<Custom>);
static_assert(schemacpp::schema_v<Repeated<ScopedLeaf>, compact> ==
              schemacpp::schema_v<Repeated<ScopedLeaf>>);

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
  std::map<std::string, schemacpp::Json> fields;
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
  const auto encoded = schemacpp::encode(fields);
  REQUIRE(encoded);
  return encoded->text;
}

void check_equivalent(const std::string_view text, const std::string_view inlined) {
  REQUIRE(text.size() < inlined.size());
  const auto schema = JsonView::parse(text);
  REQUIRE(schema);
  // Sorting the properties moves text and changes none of it.
  CHECK(std::ranges::is_permutation(schema->to_json().text, text));
  const auto definitions = schema->find("$defs");
  REQUIRE(definitions);
  CHECK(expanded(*schema, *definitions) == JsonView::parse(inlined)->to_json().text);
}

template <typename Model> void check_equivalent() {
  check_equivalent(schemacpp::schema_v<Model, compact>, schemacpp::schema_v<Model>);
}

} // namespace compact_schema

TEST_CASE("compact schemas share repeated and recursive aggregates without changing "
          "meaning") {
  using namespace compact_schema;
  check_equivalent<Repeated<Blue>>();
  check_equivalent<Level3>();
  check_equivalent<Team>();
  check_equivalent<Defaults>();
  check_equivalent<Paint>();
  check_equivalent<Crates>();
  CHECK(JsonView::parse(schemacpp::schema_v<Level7, compact>)->find("$defs")->size() ==
        7);
  CHECK(schemacpp::schema_v<Defaults, compact>.contains(
      R"("default":{"id":3,"text":"Ann"})"));

  constexpr auto root = schemacpp::schema_v<Tree, compact>;
  CHECK(root.contains(R"("children":{"items":{"$ref":"#"})"));
  CHECK(root.contains(R"("first":{"$ref":"#/$defs/0"})"));
  constexpr auto forest = schemacpp::schema_v<std::vector<Tree>, compact>;
  CHECK(forest.contains(R"("items":{"$ref":"#/$defs/compact_schema.Tree"})"));
  CHECK(forest.contains(R"("last":{"$ref":"#/$defs/0"})"));
  CHECK(std::ranges::is_permutation(JsonView::parse(forest)->to_json().text, forest));
}

namespace compact_schema {

using Contacts = Repeated<Person>;
// A result always has the age, so a schema for one requires it. As an input it may be
// left out.
constexpr std::string_view contacts_as_output =
    R"({"$defs":{"0":{"additionalProperties":false,)"
    R"("properties":{"name":{"minLength":1,"type":"string"},"age":{"type":"integer"}},)"
    R"("required":["name","age"],"type":"object"}},)"
    R"("additionalProperties":false,"properties":{)"
    R"("first":{"$ref":"#/$defs/0","description":"A person","title":"Person"},)"
    R"("second":{"$ref":"#/$defs/0","description":"A person","title":"Person"}},)"
    R"("required":["first","second"],"type":"object"})";
struct Badge {
  int age;
};
struct Session {
  Badge badge;
};

struct Roster {
  [[= schemacpp::tool{"Check both contacts"}]] Contacts check(Contacts contacts) const {
    return contacts;
  }

  [[= schemacpp::tool{"Clear all contacts"}]] schemacpp::Status clear() { return {}; }
};

} // namespace compact_schema

template <> struct schemacpp::supplier<compact_schema::Badge, compact_schema::Session> {
  static compact_schema::Badge supply(const compact_schema::Session& context) {
    return context.badge;
  }
};

namespace compact_schema::catalog {

[[= schemacpp::tool{"Set the main contact"}]] inline schemacpp::Result<Contacts>
    update([[= schemacpp::description{"Main contact"}]] Person first, Person second,
           Badge badge, bool use_badge = true) {
  if (use_badge) {
    first.age = badge.age;
  }
  return Contacts{.first = std::move(first), .second = std::move(second)};
}

[[= schemacpp::tool{"Register a guest"}]] inline void
    register_guest([[= schemacpp::description{"Guest"}]] Person first, Person second) {
  static_cast<void>(first);
  static_cast<void>(second);
}

} // namespace compact_schema::catalog

TEST_CASE("compact tool schemas are self-contained and preserve parameter facts") {
  using namespace compact_schema;
  using Args = schemacpp::arguments_t<^^catalog::update, Session>;
  static constexpr auto standard = schemacpp::describe<^^catalog, Session>();
  static constexpr auto described = schemacpp::describe<^^catalog, compact, Session>();
  static_assert(described[0].input_schema == schemacpp::input_schema_v<Args, compact>);
  static_assert(described[0].output_schema == contacts_as_output);
  static_assert(described[1].output_schema.empty());
  CHECK(described[0].input_schema.contains("Main contact"));
  CHECK(described[1].input_schema.contains("Guest"));
  CHECK_FALSE(described[0].input_schema.contains(R"("badge")"));
  // The argument with a default is not among them.
  CHECK(described[0].input_schema.contains(R"("required":["first","second"])"));

  const auto tools = schemacpp::bind<^^catalog, compact, Session>();
  REQUIRE(tools.size() == described.size());
  for (std::size_t i = 0; i < tools.size(); ++i) {
    CAPTURE(i);
    CHECK(tools[i].input_schema.text == described[i].input_schema);
    check_equivalent(described[i].input_schema, standard[i].input_schema);
  }
  REQUIRE(tools[0].output_schema);
  CHECK(tools[0].output_schema->text == described[0].output_schema);
  check_equivalent(described[0].output_schema, standard[0].output_schema);
  CHECK_FALSE(tools[1].output_schema);

  const Session session{.badge = {.age = 41}};
  const auto plain = schemacpp::bind<^^catalog::update, Session>();
  const auto text = R"({"first":{"name":"Ana"},"second":{"name":"Bea"}})";
  const auto result = tools[0].invoke(session, text);
  const auto control = plain[0].invoke(session, text);
  REQUIRE(result);
  REQUIRE(control);
  CHECK(result->text == control->text);
  CHECK(result->text ==
        R"({"first":{"age":41,"name":"Ana"},"second":{"age":18,"name":"Bea"}})");
  for (const auto invalid :
       {R"({"first":{"name":""},"second":{"name":"Bea"}})",
        R"({"first":{"name":"Ana"},"second":{"name":"Bea"},"use_badge":null})"}) {
    const auto failed = tools[0].invoke(session, invalid);
    const auto expected = plain[0].invoke(session, invalid);
    REQUIRE_FALSE(failed);
    REQUIRE_FALSE(expected);
    CHECK(failed.error().issues == expected.error().issues);
  }
}

TEST_CASE("compact toolbox and typed tools infer the same input and output") {
  using namespace compact_schema;
  static constexpr auto described = schemacpp::describe<Roster, compact>();
  static_assert(described[0].input_schema ==
                schemacpp::input_schema_v<Contacts, compact>);
  static_assert(described[0].output_schema == contacts_as_output);
  static_assert(described[1].output_schema.empty());
  const auto tools = schemacpp::bind<compact>(std::make_shared<Roster>());
  REQUIRE(tools.size() == 2);
  REQUIRE(tools[0].output_schema);
  CHECK(tools[0].input_schema.text == described[0].input_schema);
  CHECK(tools[0].output_schema->text == described[0].output_schema);
  CHECK_FALSE(tools[1].output_schema);

  const auto manual = schemacpp::make_tool<Contacts, compact>(
      "check", "Check both contacts", [](Contacts contacts) { return contacts; });
  REQUIRE(manual.output_schema);
  CHECK(manual.input_schema.text == described[0].input_schema);
  CHECK(manual.output_schema->text == described[0].output_schema);
  const auto invalid = schemacpp::make_tool<Contacts, compact>(
      "bad", "Return an invalid result", [](Contacts) { return Contacts{}; });
  const auto failed =
      invalid.invoke(R"({"first":{"name":"Ana"},"second":{"name":"Bea"}})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message.empty());
}
