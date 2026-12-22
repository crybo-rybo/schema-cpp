// SchemaMode::strict, the form for the strict modes of Claude and OpenAI. Three
// properties are checked, two of them on generated documents:
//   - a strict schema uses only what both providers document;
//   - a value that encode writes, with every member present, satisfies it;
//   - decode refuses a document that satisfies it only for a rule that it states.

#include "value_generator.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <inplace_vector>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace schemacpp::annotations;
using schemacpp::JsonRef;
using schemacpp::JsonView;
using schemacpp::SchemaMode;

template <typename Type>
constexpr std::string_view strict_v = schemacpp::schema_v<Type, SchemaMode::strict>;

template <typename Type>
constexpr std::string_view refusal_v = schemacpp::strict_schema_diagnostic<Type>();

// ---- Models ------------------------------------------------------------------

enum class[[= description{"Where the data is kept"}]] Region {
  eu[[= title{"Europe"}]],
  us[[= title{"United \"States\""}]],
  other,
};

struct[[ = tag{"circle"}, = tag_key{"kind"} ]] Circle {
  double radius{1.5};
};

struct[[ = tag{"label"}, = tag_key{"kind"}, = default_tag ]] Label {
  std::string text{"a"};
};

struct[[= skip_null]] Page {
  std::optional<std::string> next_cursor;
  [[= emit_null]] std::optional<std::uint64_t> total;
};

struct Point {
  int x{1};
  int y{};
};

// Without a rule on a value's size, which `encode` would not hold it to.
struct Everything {
  bool flag{};
  std::int64_t whole{};
  std::uint64_t unsigned_whole{7};
  float single{0.1F};
  double real{};
  std::string text{"a \"quoted\"\ndefault"};
  std::vector<std::byte> bytes;
  schemacpp::literal<"2.0"> version;
  schemacpp::literal<3> revision;
  schemacpp::literal<true> enabled;
  Region region{Region::us};
  [[= name{"a \"key\" to \\ escape\n"}]] std::string renamed;
  [[= alias{"old_name"}]] std::string aliased;
  std::optional<double> nullable{2.5};
  [[= skip_null]] std::optional<int> omitted;
  [[= flatten]] Page page;
  std::vector<std::optional<std::string>> texts;
  std::inplace_vector<bool, 3> flags;
  std::array<Region, 2> regions{};
  std::array<int, 0> none{};
  std::set<std::string> words;
  std::vector<std::variant<std::monostate, Circle, Label>> tagged;
  std::variant<bool, std::string, std::vector<Point>, Point> by_kind;
  std::optional<std::variant<Circle, Label>> maybe;
  std::optional<Point> point{Point{.x = 3}};
};

struct[[ = transparent, = description{"A TCP port"} ]] Port {
  [[= range{.min = 1, .max = 65535}]] std::uint32_t value{1};
};

struct[[ = tag{"limit"}, = tag_key{"kind"} ]] Limit {
  [[= range{.exclusive_min = 0}]] double most{1};
};

struct[[ = tag{"names"}, = tag_key{"kind"} ]] Names {
  [[= items{.max = 1}]] std::vector<std::string> names;
};

// Every rule that `decode` holds a value to and that a keyword states.
struct Rules {
  [[ = description{"Search query"}, = length{.min = 1, .max = 6} ]] std::string query;
  [[= range{.min = 1, .max = 50}]] int limit{10};
  [[
    = description{"How sure?"}, = range{.min = 0, .exclusive_max = 100},
    = multiple_of{0.5}
  ]] double ratio{};
  std::uint32_t offset{};
  std::int16_t small{};
  [[ = description{"From the last page"},
     = length{.max = 2} ]] std::optional<std::string>
      cursor;
  [[ = skip_null, = range{.exclusive_min = 0, .max = 2} ]] std::optional<int> depth;
  [[= items{.min = 1, .max = 2}]] std::vector<Port> ports{Port{}};
  [[= items{.min = 2}]] std::vector<int> several{1, 2};
  std::inplace_vector<bool, 1> flag;
  std::array<int, 2> pair{};
  std::set<int> numbers;
  std::vector<std::byte> bytes;
  std::vector<std::variant<Limit, Names>> filters;
};

// What only describes a value: `decode` holds it to none of these.
struct Annotated {
  [[= title{"Title"}]] std::string titled;
  [[= deprecated]] std::optional<std::string> old;
  [[= format{"date-time"}]] std::string time;
  [[= format{"uri"}]] std::string link;
  [[= pattern{"^\\d{3}-[a-z]+\\.\"$"}]] std::string code;
  [[= pattern{"^(a|b)$"}]] std::optional<std::string> either;
  [[
    = keyword{"examples", R"(["a", {"b": 1}])"},
    = keyword_string{"x-unit", "km"}
  ]] std::string sample;
  [[= keyword{"uniqueItems", "true"}]] std::vector<std::vector<int>> rows;
};

// Annotations that a value of another type than usual can carry.
struct Formatted {
  [[= format{"date"}]] std::variant<int, std::string> either;
  [[= format{"date"}]] std::optional<std::variant<int, std::string>> any;
  [[= format{"date"}]] std::optional<std::string> maybe;
  [[= format{"date"}]] int day{};
  [[= keyword_string{"x-\"unit\\\n", "k\"m"}]] int distance{};
};

struct[[= skip_null]] Sparse {
  std::optional<int> count{};
  std::optional<std::string> note{"-"};
};

struct Filled {
  Sparse one{};
  std::vector<Sparse> many{Sparse{}, Sparse{.count = 2, .note = {}}};
  std::variant<Sparse, bool> either{};
  std::optional<Sparse> maybe{Sparse{}};
  std::vector<std::variant<Circle, Label>> shapes{Circle{}};
  int limit{10};
  double ratio{0.5};
  Region region{Region::us};
  std::array<int, 2> pair{1, 2};
  std::optional<int> none{};
  std::string text{"a \"b\""};
};

namespace tools {
[[= tool{"Search the index"}]] std::string search(
    [[ = description{"What to look for"}, = length{.max = 5} ]] std::string query,
    const Region region, std::optional<int> limit, std::optional<bool> exact) {
  return query + "/" + std::string{schemacpp::enumerator_name(region)} + "/" +
         (limit ? std::to_string(*limit) : "any") + (exact.value_or(false) ? "!" : "");
}

using Pong = std::map<std::string, int>;

[[= tool{"Check that the index answers"}]] Pong ping() { return {{"up", 1}}; }
} // namespace tools

using SearchArguments = schemacpp::arguments_t<^^tools::search>;
using PingArguments = schemacpp::arguments_t<^^tools::ping>;

// ---- A reader of strict schemas ----------------------------------------------

struct Parsed {
  // In an array, because only a range hands out a JsonRef.
  explicit Parsed(const std::string_view text)
      : outer{JsonView::parse("[" + std::string{text} + "]").value()} {}

  [[nodiscard]] JsonRef root() const {
    const auto items = outer.elements();
    return *items.begin();
  }

  JsonView outer;
};

[[nodiscard]] JsonRef member_of(const JsonRef object, const std::string_view name) {
  const auto found = object.find(name);
  REQUIRE(found);
  return *found;
}

[[nodiscard]] bool is_type(const JsonRef schema, const std::string_view name) {
  const auto type = schema.find("type");
  return type && type->string() == name;
}

// Titles and descriptions, and otherwise only what a kind of schema is `allowed`.
void check_keywords(const JsonRef schema,
                    const std::vector<std::string_view>& allowed) {
  for (const auto [key, value] : schema.members()) {
    CAPTURE(key);
    if (key == "title" || key == "description") {
      REQUIRE(value.is_string());
    } else {
      REQUIRE(std::ranges::contains(allowed, key));
    }
  }
}

void check_documented(JsonRef schema);

void check_object(const JsonRef schema) {
  check_keywords(schema, {"type", "properties", "required", "additionalProperties"});
  REQUIRE(member_of(schema, "additionalProperties").boolean() == false);
  const auto properties = member_of(schema, "properties");
  const auto required = member_of(schema, "required");
  REQUIRE(required.size() == properties.size());
  // Every property is required, in the order that a model writes them.
  const char* previous = nullptr;
  for (const auto name : required.elements()) {
    const auto property = member_of(properties, name.string().value());
    REQUIRE(std::less<>{}(previous, property.source().data()));
    previous = property.source().data();
    check_documented(property);
  }
}

// The rules of both providers, as they documented them on 2026-12-22.
void check_documented(const JsonRef schema) {
  INFO(schema.source());
  if (const auto alternatives = schema.find("anyOf")) {
    check_keywords(schema, {"anyOf"});
    REQUIRE(alternatives->size() > 0);
    for (const auto alternative : alternatives->elements()) {
      check_documented(alternative);
    }
  } else if (is_type(schema, "object")) {
    check_object(schema);
  } else if (is_type(schema, "array")) {
    check_keywords(schema, {"type", "items", "minItems"});
    const auto fewest = schema.find("minItems");
    REQUIRE((!fewest || fewest->integer() == 0 || fewest->integer() == 1));
    check_documented(member_of(schema, "items"));
  } else if (is_type(schema, "string")) {
    check_keywords(schema,
                   {"type", "enum", "minLength", "maxLength", "pattern", "format"});
    const std::set<std::string_view> formats{"date-time", "time",  "date",
                                             "duration",  "email", "hostname",
                                             "ipv4",      "ipv6",  "uuid"};
    const auto format = schema.find("format");
    REQUIRE((!format || formats.contains(format->string().value())));
  } else {
    const std::set<std::string_view> others{"integer", "number", "boolean", "null"};
    REQUIRE(others.contains(member_of(schema, "type").string().value()));
    check_keywords(schema, {"type", "enum"});
  }
}

[[nodiscard]] bool size_fits(const std::size_t size, const JsonRef schema,
                             const std::string_view least,
                             const std::string_view most) {
  const auto min = schema.find(least);
  const auto max = schema.find(most);
  return (!min || size >= min->unsigned_integer()) &&
         (!max || size <= max->unsigned_integer());
}

[[nodiscard]] bool satisfies(JsonRef value, JsonRef schema);

[[nodiscard]] bool object_satisfies(const JsonRef value, const JsonRef properties) {
  return value.is_object() && value.size() == properties.size() &&
         std::ranges::all_of(value.members(), [&](const auto& member) {
           const auto property = properties.find(member.first);
           return property && satisfies(member.second, *property);
         });
}

[[nodiscard]] bool array_satisfies(const JsonRef value, const JsonRef schema) {
  const auto items = member_of(schema, "items");
  return value.is_array() && size_fits(value.size(), schema, "minItems", "maxItems") &&
         std::ranges::all_of(value.elements(), [items](const JsonRef item) {
           return satisfies(item, items);
         });
}

[[nodiscard]] bool string_satisfies(const JsonRef value, const JsonRef schema) {
  const auto starts_character = [](const char byte) { return (byte & 0xC0) != 0x80; };
  return value.is_string() && size_fits(static_cast<std::size_t>(std::ranges::count_if(
                                            *value.string(), starts_character)),
                                        schema, "minLength", "maxLength");
}

[[nodiscard]] bool satisfies(const JsonRef value, const JsonRef schema) {
  if (const auto alternatives = schema.find("anyOf")) {
    return std::ranges::any_of(alternatives->elements(), [value](const JsonRef part) {
      return satisfies(value, part);
    });
  }
  if (const auto choices = schema.find("enum")) {
    return std::ranges::contains(choices->elements(), value);
  }
  if (is_type(schema, "object")) {
    return object_satisfies(value, member_of(schema, "properties"));
  }
  if (is_type(schema, "array")) {
    return array_satisfies(value, schema);
  }
  if (is_type(schema, "string")) {
    return string_satisfies(value, schema);
  }
  return is_type(schema, "integer")   ? value.is_integer()
         : is_type(schema, "number")  ? value.is_number()
         : is_type(schema, "boolean") ? value.is_bool()
                                      : value.is_null();
}

// Writes a document that a strict schema allows, as a constrained model does: the
// properties in the order of the schema, and no rule but those its keywords state.
[[nodiscard]] std::string document_for(JsonRef schema, Generator& generator);

[[nodiscard]] std::string object_for(const JsonRef schema, Generator& generator) {
  const auto properties = member_of(schema, "properties");
  std::string text{};
  for (const auto name : member_of(schema, "required").elements()) {
    text += text.empty() ? "{" : ",";
    text += name.source();
    text += ":" + document_for(member_of(properties, name.string().value()), generator);
  }
  return text.empty() ? "{}" : text + "}";
}

[[nodiscard]] std::string array_for(const JsonRef schema, Generator& generator) {
  const auto fewest = schema.find("minItems");
  std::string text{};
  for (auto count = generator.below(4) + (fewest ? *fewest->unsigned_integer() : 0);
       count > 0; --count) {
    text += text.empty() ? "[" : ",";
    text += document_for(member_of(schema, "items"), generator);
  }
  return text.empty() ? "[]" : text + "]";
}

[[nodiscard]] std::string scalar_for(const JsonRef schema, Generator& generator) {
  if (is_type(schema, "string")) {
    std::string text{};
    do {
      text = schemacpp::escape_json_string(
          generator.below(2) == 0 ? generator.make<std::string>()
                                  : generator.pick<std::string>({"AA==", "AAEC"}));
    } while (!satisfies(Parsed{text}.root(), schema));
    return text;
  }
  using Texts = std::initializer_list<std::string>;
  return generator.pick(
      is_type(schema, "integer")   ? Texts{"-40000", "-1", "0", "1", "2", "49", "40000"}
      : is_type(schema, "number")  ? Texts{"-1", "0", "0.5", "0.3", "99.5", "100"}
      : is_type(schema, "boolean") ? Texts{"true", "false"}
                                   : Texts{"null"});
}

[[nodiscard]] std::string document_for(const JsonRef schema, Generator& generator) {
  const auto any_of = [&generator](const JsonRef choices) {
    return choices.at(generator.below(choices.size())).value();
  };
  if (const auto alternatives = schema.find("anyOf")) {
    return document_for(any_of(*alternatives), generator);
  }
  if (const auto choices = schema.find("enum")) {
    return std::string{any_of(*choices).source()};
  }
  return is_type(schema, "object")  ? object_for(schema, generator)
         : is_type(schema, "array") ? array_for(schema, generator)
                                    : scalar_for(schema, generator);
}

// Whether `schema` states, at the path of `issue`, the rule that the issue reports.
[[nodiscard]] bool states(const JsonRef schema, const schemacpp::Issue& issue) {
  auto path = std::span{issue.path};
  auto rule = issue.reason + ".";
  if (rule == "duplicates an earlier item.") {
    path = path.first(path.size() - 1);
    rule = "must have no duplicate items.";
  } else if (issue.kind == schemacpp::IssueKind::out_of_range) {
    // The limit of the C++ type, which decode reports before a tighter one.
    rule = issue.reason.substr(0, issue.reason.rfind(' ') + 1);
  }
  rule.front() = 'M';
  std::vector<JsonRef> open{schema};
  for (std::size_t at = 0; at < open.size(); ++at) {
    if (const auto alternatives = open[at].find("anyOf")) {
      open.append_range(alternatives->elements());
    }
  }
  if (path.empty()) {
    return std::ranges::any_of(open, [&rule](const JsonRef part) {
      const auto text = part.find("description");
      return text && text->string()->contains(rule);
    });
  }
  auto rest = issue;
  rest.path.erase(rest.path.begin());
  return std::ranges::any_of(open, [&](const JsonRef part) {
    const auto* key = std::get_if<std::string>(&issue.path.front());
    const auto inner = key == nullptr ? part.find("items")
                       : is_type(part, "object")
                           ? member_of(part, "properties").find(*key)
                           : std::nullopt;
    return inner && states(*inner, rest);
  });
}

} // namespace

using Described = std::tuple<Everything, Rules, Annotated, Formatted, Filled,
                             SearchArguments, PingArguments, Page>;

TEMPLATE_LIST_TEST_CASE("a strict schema uses only what both providers document", "",
                        Described) {
  const Parsed schema{strict_v<TestType>};
  REQUIRE(is_type(schema.root(), "object"));
  check_documented(schema.root());
}

// Checks each default that a description gives as JSON, and returns how many it gives.
std::size_t check_defaults(const JsonRef schema) {
  std::size_t count = 0;
  for (const auto [key, value] : member_of(schema, "properties").members()) {
    const auto description = value.find("description");
    const auto text = description ? *description->string() : std::string_view{};
    const auto start = text.rfind("Default: ");
    if (start == std::string_view::npos) {
      continue;
    }
    const auto fallback = text.substr(start + 9, text.size() - start - 10);
    CAPTURE(key, fallback);
    ++count;
    if (!fallback.starts_with('"')) { // A string is shown as it reads, not as JSON.
      REQUIRE(satisfies(Parsed{fallback}.root(), value));
    }
  }
  return count;
}

TEST_CASE("a default in a description satisfies the strict schema") {
  const Parsed filled{strict_v<Filled>};
  CHECK(check_defaults(filled.root()) == 11);
  const auto properties = member_of(filled.root(), "properties");
  CHECK(member_of(member_of(properties, "one"), "description").string() ==
        R"(Default: {"count":null,"note":"-"}.)");
  CHECK(member_of(member_of(properties, "many"), "description").string() ==
        R"(Default: [{"count":null,"note":"-"},{"count":2,"note":null}].)");
}

TEST_CASE("a strict schema describes an annotation where no provider documents it") {
  const Parsed schema{strict_v<Formatted>};
  const auto properties = member_of(schema.root(), "properties");
  for (const auto* const name : {"either", "any", "day"}) {
    CAPTURE(name);
    const auto text = member_of(member_of(properties, name), "description").string();
    CHECK(text.value().starts_with(R"(Format: "date".)"));
  }
  const auto maybe = member_of(member_of(properties, "maybe"), "anyOf").elements();
  CHECK(member_of(*maybe.begin(), "format").string() == "date");
  CHECK(member_of(member_of(properties, "distance"), "description")
            .string()
            .value()
            .starts_with("X-\"unit\\\n: \"k\"m\"."));
}

TEST_CASE("what encode writes satisfies the strict schema if every member is there") {
  const Parsed schema{strict_v<Everything>};
  std::size_t satisfied = 0;
  for (std::uint64_t seed = 1; seed <= 500; ++seed) {
    CAPTURE(seed);
    const auto value = Generator{seed}.make<Everything>();
    const auto text = schemacpp::encode(value).value().text;
    CAPTURE(text);
    // encode leaves an empty skip_null member out, and the schema requires it.
    const bool complete =
        schemacpp::decode<Everything>(text, {.require_all_members = true}).has_value();
    REQUIRE(satisfies(Parsed{text}.root(), schema.root()) == complete);
    satisfied += complete ? 1 : 0;
  }
  CHECK(satisfied > 100);

  Rules rules{};
  rules.query = "abcdef";
  rules.depth = 1;
  const auto valid = schemacpp::encode(rules, {.validate = true});
  REQUIRE(valid);
  CHECK(satisfies(Parsed{valid->text}.root(), Parsed{strict_v<Rules>}.root()));
}

TEMPLATE_TEST_CASE(
    "decode refuses what satisfies a strict schema only for a rule in it", "",
    Everything, Rules, Annotated, SearchArguments) {
  const Parsed schema{strict_v<TestType>};
  std::size_t accepted = 0;
  std::set<std::string> broken;
  for (std::uint64_t seed = 1; seed <= 2000; ++seed) {
    Generator generator{seed};
    const auto text = document_for(schema.root(), generator);
    CAPTURE(seed, text);
    REQUIRE(satisfies(Parsed{text}.root(), schema.root()));
    const auto decoded = schemacpp::decode<TestType>(text);
    if (decoded) {
      ++accepted;
      continue;
    }
    for (const auto& issue : decoded.error().issues) {
      CAPTURE(schemacpp::json_path(issue.path), issue.reason);
      REQUIRE(states(schema.root(), issue));
      broken.insert(issue.reason);
    }
  }
  CAPTURE(accepted, broken);
  if constexpr (std::same_as<TestType, Rules>) {
    CHECK(broken == std::set<std::string>{
                        "duplicates an earlier item", "must be a multiple of 0.5",
                        "must be an array of exactly 2 items",
                        "must be at least -32768", "must be at least 0",
                        "must be at least 1", "must be at most 32767",
                        "must be at most 2", "must be at most 50",
                        "must be greater than 0", "must be less than 100",
                        "must be valid base64", "must have at least 2 items",
                        "must have at most 1 item", "must have at most 2 items"});
  } else {
    CHECK(accepted > 0);
  }
}

struct Search {
  [[ = description{"What to look for."},
     = length{.min = 1, .max = 100} ]] std::string query;
  [[ = description{"Results per page"}, = range{.min = 1, .max = 50} ]] int limit{10};
  [[= range{.exclusive_max = 1}]] std::optional<double> score;
  std::uint16_t port;
  [[= items{.max = 3}]] std::vector<std::string> tags;
  std::vector<std::variant<Limit, Label>> filters;
  schemacpp::literal<"v2"> version;
};

TEST_CASE("a strict schema says in descriptions what it drops") {
  CHECK(
      strict_v<Search> ==
      R"({"additionalProperties":false,"properties":{)"
      R"("query":{"description":"What to look for. Must have at least 1 character. )"
      R"(Must have at most 100 characters.","maxLength":100,"minLength":1,"type":"string"},)"
      R"("limit":{"description":"Results per page. Must be at least 1. )"
      R"(Must be at most 50. Default: 10.","type":"integer"},)"
      R"("score":{"anyOf":[{"description":"Must be less than 1.","type":"number"},)"
      R"({"type":"null"}]},)"
      // Of the limits that C++ types set, only a 16-bit one is said.
      R"("port":{"description":"Must be at least 0. Must be at most 65535.",)"
      R"("type":"integer"},)"
      R"("tags":{"description":"Must have at most 3 items.",)"
      R"("items":{"type":"string"},"type":"array"},)"
      R"("filters":{"items":{"anyOf":[{"additionalProperties":false,"properties":{)"
      R"("kind":{"enum":["limit"],"type":"string"},)"
      R"("most":{"description":"Must be greater than 0. Default: 1.","type":"number"}},)"
      R"("required":["kind","most"],"type":"object"},)"
      // The standard schema lets a model leave out the tag of a default_tag.
      R"({"additionalProperties":false,"properties":{)"
      R"("kind":{"enum":["label"],"type":"string"},)"
      R"("text":{"description":"Default: \"a\".","type":"string"}},)"
      R"("required":["kind","text"],"type":"object"}]},"type":"array"},)"
      R"("version":{"enum":["v2"],"type":"string"}},)"
      R"("required":["query","limit","score","port","tags","filters","version"],)"
      R"("type":"object"})");
}

TEST_CASE("a strict schema describes the annotations that providers may refuse") {
  CHECK(strict_v<Annotated> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("titled":{"title":"Title","type":"string"},)"
        R"("old":{"anyOf":[{"description":"Deprecated: true.","type":"string"},)"
        R"({"type":"null"}]},)"
        R"("time":{"format":"date-time","type":"string"},)"
        R"("link":{"description":"Format: \"uri\".","type":"string"},)"
        R"("code":{"pattern":"^\\d{3}-[a-z]+\\.\"$","type":"string"},)"
        R"("either":{"anyOf":[{"description":"Pattern: \"^(a|b)$\".","type":"string"},)"
        R"({"type":"null"}]},)"
        R"("sample":{"description":"Examples: [\"a\",{\"b\":1}]. X-unit: \"km\".",)"
        R"("type":"string"},)"
        R"("rows":{"description":"Must have no duplicate items.",)"
        R"("items":{"items":{"type":"integer"},"type":"array"},"type":"array"}},)"
        R"("required":["titled","old","time","link","code","either","sample","rows"],)"
        R"("type":"object"})");
}

template <pattern Text> struct Patterned {
  [[= Text]] std::string text;
};

template <pattern Text> bool keeps_pattern() {
  return JsonView::parse(strict_v<Patterned<Text>>)
      .value()
      .at_pointer("/properties/text/pattern")
      .has_value();
}

TEST_CASE("a strict schema keeps the patterns that Claude documents") {
  CHECK(keeps_pattern<"^[A-Z]{2}(-\\d{1,3})?\\s*.+$">());
  CHECK(keeps_pattern<"\\$\\{x\\}">());
  CHECK(keeps_pattern<"\u00E9{2,}">());
  CHECK(keeps_pattern<"[a+b][*+?{|()]*[^|]{3}[\\]\\-\\d.]?">());
  CHECK(keeps_pattern<"^[A-Z]:\\\\[\\\\\\w]+$">());
  CHECK_FALSE(keeps_pattern<"a|b">());
  CHECK_FALSE(keeps_pattern<"(?=a)b">());
  CHECK_FALSE(keeps_pattern<"(?:a)b">());
  CHECK_FALSE(keeps_pattern<"(a)\\1">());
  CHECK_FALSE(keeps_pattern<"\\ba">());
  CHECK_FALSE(keeps_pattern<"a+?">());
  CHECK_FALSE(keeps_pattern<"a{1,3}?">());
  CHECK_FALSE(keeps_pattern<"a{1,100}">());
  CHECK_FALSE(keeps_pattern<"a{,3}">());
  CHECK_FALSE(keeps_pattern<"a{}">());
  CHECK_FALSE(keeps_pattern<"a{,}">());
  CHECK_FALSE(keeps_pattern<"a{1,2,3}">());
  CHECK_FALSE(keeps_pattern<"a{1,2">());
  CHECK_FALSE(keeps_pattern<"[a|b]|c">());
  CHECK_FALSE(keeps_pattern<"[]">());
  CHECK_FALSE(keeps_pattern<"[^]a">());
  CHECK_FALSE(keeps_pattern<"[a">());
  CHECK_FALSE(keeps_pattern<"[[:alpha:]]">());
  CHECK_FALSE(keeps_pattern<"[\\b]">());
  CHECK_FALSE(keeps_pattern<"a\\\\|b">());
  CHECK_FALSE(keeps_pattern<"a{3">());
  CHECK_FALSE(keeps_pattern<"\t">());
}

// ---- Types that no strict schema describes -----------------------------------

struct Tagged {
  std::map<std::string, int> tags;
};
struct Open {
  std::optional<Tagged> inner;
};
struct Extended {
  int id{};
  [[= extra]] std::map<std::string, schemacpp::Json> rest;
};
struct Raw {
  std::vector<schemacpp::Json> values;
};
struct Pairs {
  std::vector<std::pair<std::string, int>> pairs;
};
struct Branch;
struct Leaf {
  std::vector<Branch> branches;
};
struct Branch {
  std::optional<std::indirect<Leaf>> leaf;
};
struct Changes {
  schemacpp::patch_t<Point> point;
};
struct Either {
  std::variant<std::string, Tagged> value;
};
template <int Depth> struct Nested {
  Nested<Depth - 1> next;
};
template <> struct Nested<1> {
  int value{};
};

namespace tools_without_schema {
void find(std::string query, int limit = 10);
void list(std::optional<int> limit = 10);
void set(std::string key, std::optional<Raw> value);
} // namespace tools_without_schema

TEST_CASE("a type that no strict schema describes is refused with its path and a fix") {
  struct Refused {
    std::string_view text;
    std::string_view start;
    std::string_view reason;
  };
  for (const auto& [text, start, reason] : {
           Refused{refusal_v<Open>,
                   "Open has no strict schema: Open::inner.tags: std::map",
                   " is a map, and a strict schema names every key; use a std::vector"},
           Refused{
               refusal_v<Extended>, "Extended has no strict schema: Extended::rest: ",
               "carries schemacpp::extra, and a strict schema names every member; use"},
           Refused{
               refusal_v<Raw>,
               "Raw has no strict schema: Raw::values[]: schemacpp::Json holds JSON",
               " of any shape, and a strict schema describes every value; use a type"},
           Refused{
               refusal_v<Pairs>,
               "Pairs has no strict schema: Pairs::pairs[]: std::pair<",
               " gives each position of an array its own type, which a strict schema "
               "cannot; use a struct"},
           Refused{refusal_v<Leaf>,
                   "Leaf has no strict schema: Leaf::branches[].leaf: Leaf contains",
                   " itself, and a strict schema cannot be recursive; use a flat"},
           Refused{refusal_v<Changes>, "Changes has no strict schema: Changes::point: ",
                   " leaves out the members it does not change, and a strict schema "
                   "requires every member; use a struct"},
           Refused{refusal_v<Either>,
                   "Either has no strict schema: Either::value<Tagged>.tags: std::map",
                   " is a map, "},
           Refused{refusal_v<std::map<std::string, int>>, "std::map", " is a map, "},
           Refused{refusal_v<std::vector<Point>>, "std::vector<",
                   "is not a JSON object, which the root of a strict schema must be; "
                   "make it"},
           Refused{
               refusal_v<Nested<11>>,
               "Nested<11> has no strict schema: Nested<11>::"
               "next.next.next.next.next.next.next.next.next.next: Nested<1>",
               " is nested in 10 other objects, and a strict schema nests at most 10"},
           Refused{
               refusal_v<schemacpp::arguments_t<^^tools_without_schema::find>>,
               "tools_without_schema::find has no strict schema: "
               "tools_without_schema::find parameter `limit`: int has a default",
               " argument, and a strict schema has the model supply every argument"},
           // The model would send null, and never get the 10.
           Refused{refusal_v<schemacpp::arguments_t<^^tools_without_schema::list>>,
                   "tools_without_schema::list has no strict schema: "
                   "tools_without_schema::list parameter `limit`: std::optional<int>",
                   " has a default argument, and a strict schema has the model supply "
                   "every argument and cannot tell it the default; take a struct"},
           Refused{refusal_v<schemacpp::arguments_t<^^tools_without_schema::set>>,
                   "tools_without_schema::set has no strict schema: "
                   "tools_without_schema::set parameter `value`.values[]: ",
                   " holds JSON of any shape"},
           // A type outside SupportedValue is refused as it is in any mode.
           Refused{refusal_v<int*>, "int* does not satisfy schemacpp::SupportedValue",
                   ""},
       }) {
    CAPTURE(text);
    CHECK(text.starts_with(start));
    CHECK(text.contains(reason));
  }
  CHECK(refusal_v<Everything>.empty());
  CHECK(refusal_v<Nested<10>>.empty());
  CHECK(refusal_v<SearchArguments>.empty());
}

TEST_CASE("strict tools take strict arguments and return what they always did") {
  constexpr std::string_view expected =
      R"({"additionalProperties":false,"properties":{)"
      R"("query":{"description":"What to look for. Must have at most 5 characters.",)"
      R"("maxLength":5,"type":"string"},)"
      R"("region":{"description":"Where the data is kept. )"
      R"(\"eu\" means \"Europe\", \"us\" means \"United \"States\"\".",)"
      R"("enum":["eu","us","other"],"type":"string"},)"
      R"("limit":{"anyOf":[{"type":"integer"},{"type":"null"}]},)"
      R"("exact":{"anyOf":[{"type":"boolean"},{"type":"null"}]}},)"
      R"("required":["query","region","limit","exact"],"type":"object"})";
  // A result is the host's to write, so its schema is the standard one.
  constexpr auto described = schemacpp::describe<^^tools, SchemaMode::strict>();
  STATIC_REQUIRE(described[0].input_schema == expected);
  STATIC_REQUIRE(described[1].output_schema == schemacpp::schema_v<tools::Pong>);

  const auto bound = schemacpp::bind<^^tools, SchemaMode::strict>();
  CHECK(bound[0].input_schema.text == expected);
  const auto found = bound[0].invoke(
      schemacpp::Json{R"({"query":"a","region":"eu","limit":null,"exact":true})"});
  REQUIRE(found);
  CHECK(found->text == R"("a/eu/any!")");

  const auto handler = [](const Point& point) { return tools::Pong{{"x", point.x}}; };
  const auto made = schemacpp::make_tool<Point, SchemaMode::strict>("p", "P", handler);
  CHECK(made.input_schema.text == strict_v<Point>);
  CHECK(made.output_schema->text == schemacpp::schema_v<tools::Pong>);
}
