// Annotations on the parameters of a bound function. A value parameter takes
// what a data member takes, and the member that the synthesized argument object
// gives it carries them, so the schema, decoding, and its diagnostics treat a
// parameter as they treat a member.

#include "mentions.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <meta>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Book {
  std::string title{};
};

// A host's call context. schemacpp only passes it through.
struct Reader {
  std::string name{};
};

// Another library's annotation, which schemacpp does not read.
struct column {
  int index{};
};

} // namespace

namespace checks {

inline schemacpp::Status even(const std::int32_t& value) {
  if (value % 2 != 0) {
    return std::unexpected(schemacpp::rejection("must be even", "odd copies"));
  }
  return {};
}

inline schemacpp::Status lowercase(const std::string& value) {
  if (std::ranges::any_of(
          value, [](const char letter) { return letter >= 'A' && letter <= 'Z'; })) {
    return std::unexpected(schemacpp::rejection("must be lowercase"));
  }
  return {};
}

} // namespace checks

namespace catalog {

[[= schemacpp::tool{"Search the catalog"}]] inline std::vector<Book>
    search([[= schemacpp::description{"Title or author"}]] std::string query,
           [[= schemacpp::range{.min = 1, .max = 50}]] std::int32_t limit) {
  return std::vector<Book>(static_cast<std::size_t>(limit), Book{.title = query});
}

// The annotations that name a member, bound a string, and bound a number.
[[= schemacpp::tool{"Find a shelf"}]] inline std::string shelf(
    [[ = schemacpp::name{"shelf-id"}, = schemacpp::title{"Shelf"} ]] std::string shelf,
    [[
      = schemacpp::length{.min = 2, .max = 8}, = schemacpp::pattern{"^[a-z]+$"}
    ]] std::string aisle,
    [[= schemacpp::multiple_of{2}]] std::int32_t page_size) {
  return shelf + ":" + aisle + ":" + std::to_string(page_size);
}

// The annotations that bound a sequence, add a keyword, and let an optional
// parameter be left out.
[[= schemacpp::tool{"Browse the shelves"}]] inline std::string browse(
    [[
      = schemacpp::items{.max = 2}, = schemacpp::keyword{"uniqueItems", "true"}
    ]] std::vector<std::string>
        genres,
    [[ = schemacpp::skip_null,
       = schemacpp::keyword_string{"format", "date"} ]] std::optional<std::string>
        since) {
  return std::to_string(genres.size()) + ":" + since.value_or("ever");
}

// Validators on parameters, one of them after a constraint, and an optional
// parameter that nothing lets the input leave out.
[[= schemacpp::tool{"Reserve copies"}]] inline std::string
    reserve([[ = schemacpp::range{.min = 1},
               = schemacpp::check<&checks::even> ]] std::int32_t copies,
            [[= schemacpp::check<&checks::lowercase>]] std::string holder,
            std::optional<std::int32_t> floor) {
  return holder + ":" + std::to_string(copies) + ":" +
         std::to_string(floor.value_or(-1));
}

// A context is no argument; the values after it are annotated as any others.
[[= schemacpp::tool{"Lend a book"}]] inline std::string lend(
    const Reader& reader, [[
      = schemacpp::description{"Days until it is due"}, = schemacpp::range{.min = 1}
    ]] std::int32_t days) {
  return reader.name + ":" + std::to_string(days);
}

// The annotations are on the first declaration only; the definition repeats
// none of them, and a later declaration adds one more.
[[= schemacpp::tool{"Renew a loan"}]] std::int32_t
    renew([[= schemacpp::range{.max = 3}]] std::int32_t times);

inline std::int32_t renew(std::int32_t times) { return times; }

std::int32_t renew([[= schemacpp::description{"How many times"}]] std::int32_t times);

} // namespace catalog

// A function that is no tool, bound by hand with arguments_t and apply().
namespace ledger {

inline std::int32_t charge(
    [[ = schemacpp::name{"amount"}, = schemacpp::range{.min = 0} ]] std::int32_t cents,
    [[= column{3}]] std::string memo) {
  return cents + static_cast<std::int32_t>(memo.size());
}

} // namespace ledger

namespace invalid_parameters {

[[= schemacpp::tool{"Tag"}]] inline std::string
    emit_null_param(std::string query,
                    [[= schemacpp::emit_null]] std::optional<std::string> tag) {
  return query + tag.value_or("");
}
[[= schemacpp::tool{"Search"}]] inline std::string
    misapplied_constraint(std::string query,
                          [[= schemacpp::length{.max = 9}]] int limit) {
  return query + std::to_string(limit);
}
[[= schemacpp::tool{"Volume"}]] inline int duplicate_constraint(
    [[ = schemacpp::range{.min = 0}, = schemacpp::range{.max = 11} ]] int level) {
  return level;
}
int crossed_range([[= schemacpp::range{.min = 10, .max = 1}]] int level);
[[= schemacpp::tool{"Span"}]] inline int
    duplicate_key(int from, [[= schemacpp::name{"from"}]] int until) {
  return until - from;
}
[[= schemacpp::tool{"Tag"}]] inline std::string defaulted_skip_null(
    std::string query,
    [[= schemacpp::skip_null]] std::optional<std::string> tag = std::nullopt) {
  return query + tag.value_or("");
}
[[= schemacpp::tool{"Search"}]] inline std::string
    flattened_param(std::string query, [[= schemacpp::flatten]] Book page) {
  return query + page.title;
}

[[= schemacpp::tool{"Skip"}]] inline int
    skipped_param([[= schemacpp::skip]] int x = 1) {
  return x;
}
[[= schemacpp::tool{"Extra"}]] inline std::size_t
    extra_param([[= schemacpp::extra]] std::map<std::string, int> rest) {
  return rest.size();
}

} // namespace invalid_parameters

// A function's own rename_all never renames its arguments, so the diagnostic
// and the synthesized arguments agree on each key.
namespace renamed_function {
[[= schemacpp::rename_all{schemacpp::camel_case}]] inline int
    sum(int first_arg, [[= schemacpp::alias{"first_arg"}]] int other) {
  return first_arg + other;
}
[[= schemacpp::rename_all{schemacpp::camel_case}]] inline int pair(int a_b, int aB) {
  return a_b + aB;
}
} // namespace renamed_function

static_assert(mentions(schemacpp::arguments_diagnostic<^^renamed_function::sum>(),
                       "which both map to the JSON key \"first_arg\""));
static_assert(schemacpp::arguments_diagnostic<^^renamed_function::pair>().empty());
static_assert(schemacpp::keys_v<schemacpp::arguments_t<^^renamed_function::pair>> ==
              std::array<std::string_view, 2>{"aB", "a_b"});

namespace {

class Desk {
public:
  [[= schemacpp::tool{"Stamp a card"}]] std::string stamp([[
    = schemacpp::description{"Card number"},
    = schemacpp::range{.min = 1000, .max = 9999}
  ]] std::int32_t card) const {
    return branch_ + "#" + std::to_string(card);
  }

private:
  std::string branch_{"main"};
};

[[nodiscard]] schemacpp::Json json(const std::string_view text) {
  return schemacpp::Json{.text = std::string{text}};
}

[[nodiscard]] std::string
model_message(const schemacpp::Result<schemacpp::Json>& result) {
  REQUIRE_FALSE(result.has_value());
  return result.error().model_message;
}

// The annotation of type `Annotation` on the member of `Type` named `name`.
template <typename Type, typename Annotation>
consteval std::optional<Annotation> member_annotation(const std::string_view name) {
  for (const auto member : std::meta::nonstatic_data_members_of(
           ^^Type, std::meta::access_context::unchecked())) {
    if (std::meta::identifier_of(member) != name) {
      continue;
    }
    for (const auto annotation : std::meta::annotations_of(member)) {
      if (std::meta::remove_cv(std::meta::type_of(annotation)) == ^^Annotation) {
        return std::meta::extract<Annotation>(annotation);
      }
    }
  }
  return std::nullopt;
}

} // namespace

static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::emit_null_param>(),
             "carries schemacpp::emit_null, which undoes a class's skip_null for "
             "one member; a parameter list has no skip_null to undo"));
static_assert(mentions(
    schemacpp::tools_diagnostic<^^invalid_parameters::misapplied_constraint>(),
    "carries schemacpp::length, which applies to std::string members, not to int"));
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::duplicate_constraint>(),
             "has more than one schemacpp::range annotation"));
static_assert(
    mentions(schemacpp::arguments_diagnostic<^^invalid_parameters::crossed_range>(),
             "carries a schemacpp::range whose min, 10, exceeds its max, 1"));
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::duplicate_key>(),
             "both map to the JSON key"));
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::defaulted_skip_null>(),
             "carries schemacpp::skip_null and has a default argument"));
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::flattened_param>(),
             "carries schemacpp::flatten, which applies to data members; a parameter "
             "is one argument under one key"));

// A data-member annotation on a parameter names the public spelling and the
// reason it cannot apply, never an internal tag type.
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::skipped_param>(),
             "carries schemacpp::skip, which applies to data members; every "
             "parameter is an argument"));
static_assert(
    mentions(schemacpp::tools_diagnostic<^^invalid_parameters::extra_param>(),
             "carries schemacpp::extra, which applies to data members; collect "
             "extension properties in a member of an argument struct"));
static_assert(!mentions(
    schemacpp::tools_diagnostic<^^invalid_parameters::skipped_param>(), "_t"));

TEST_CASE("a parameter's description and range are in the schema and checked") {
  const auto tools = schemacpp::bind<^^catalog::search>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("limit":{"maximum":50,"minimum":1,"type":"integer"},)"
        R"("query":{"description":"Title or author","type":"string"}},)"
        R"("required":["limit","query"],"type":"object"})");
  CHECK(tools[0].invoke(json(R"({"query":"x","limit":2})"))->text ==
        R"([{"title":"x"},{"title":"x"}])");
  CHECK(model_message(tools[0].invoke(json(R"({"query":"x","limit":99})"))) ==
        "$.limit must be at most 50");
}

TEST_CASE("name, title, length, pattern, and multiple_of apply to a parameter") {
  const auto tools = schemacpp::bind<^^catalog::shelf>();
  REQUIRE(tools.size() == 1);
  const auto& shelf = tools[0].invoke;
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("aisle":{"maxLength":8,"minLength":2,"pattern":"^[a-z]+$","type":"string"},)"
        R"("page_size":{"multipleOf":2,"type":"integer"},)"
        R"("shelf-id":{"title":"Shelf","type":"string"}},)"
        R"("required":["aisle","page_size","shelf-id"],"type":"object"})");
  CHECK(shelf(json(R"({"shelf-id":"s1","aisle":"north","page_size":4})"))->text ==
        R"("s1:north:4")");

  // name is the key the input must use: the identifier is no member.
  CHECK(model_message(shelf(json(R"({"shelf":"s1","aisle":"north","page_size":4})"))) ==
        "$ contains unknown member \"shelf\"\n$[\"shelf-id\"] is a required member");

  // A value past a constraint is reported in the member's words. A pattern is
  // the schema's alone, as it is on a member.
  CHECK(model_message(shelf(json(R"({"shelf-id":"s1","aisle":"N","page_size":3})"))) ==
        "$.aisle must have at least 2 characters\n"
        "$.page_size must be a multiple of 2");
  CHECK(shelf(json(R"({"shelf-id":"s1","aisle":"NORTH","page_size":4})"))->text ==
        R"("s1:NORTH:4")");
}

TEST_CASE("items, keyword, keyword_string, and skip_null apply to a parameter") {
  const auto tools = schemacpp::bind<^^catalog::browse>();
  REQUIRE(tools.size() == 1);
  const auto& browse = tools[0].invoke;
  CHECK(
      tools[0].input_schema.text ==
      R"({"additionalProperties":false,"properties":{)"
      R"("genres":{"items":{"type":"string"},"maxItems":2,"type":"array","uniqueItems":true},)"
      R"("since":{"anyOf":[{"format":"date","type":"string"},{"type":"null"}]}},)"
      R"("required":["genres"],"type":"object"})");

  // skip_null lets `since` be left out, and null says the same.
  CHECK(browse(json(R"({"genres":["a"]})"))->text == R"("1:ever")");
  CHECK(browse(json(R"({"genres":[],"since":null})"))->text == R"("0:ever")");
  CHECK(browse(json(R"({"genres":[],"since":"2020-01-01"})"))->text ==
        R"("0:2020-01-01")");
  CHECK(model_message(browse(json(R"({"genres":["a","b","c"]})"))) ==
        "$.genres must have at most 2 items");
}

TEST_CASE("a parameter's validator runs on a value that meets its constraints") {
  const auto tools = schemacpp::bind<^^catalog::reserve>();
  REQUIRE(tools.size() == 1);
  const auto& reserve = tools[0].invoke;
  CHECK(reserve(json(R"({"copies":4,"holder":"ada","floor":2})"))->text ==
        R"("ada:4:2")");

  // The model is told each validator's model_message, and the host its message.
  const auto rejected = reserve(json(R"({"copies":3,"holder":"Ada","floor":null})"));
  CHECK(model_message(rejected) == "$.copies must be even\n$.holder must be lowercase");
  CHECK(rejected.error().message == "$.copies odd copies\n$.holder must be lowercase");
  REQUIRE(rejected.error().issues.size() == 2);
  CHECK(rejected.error().issues[0].kind == schemacpp::IssueKind::failed_check);

  // A value past the range is reported as that, and the validator does not run.
  CHECK(model_message(reserve(json(R"({"copies":-1,"holder":"ada","floor":null})"))) ==
        "$.copies must be at least 1");

  // An optional parameter without skip_null or a default argument may be null,
  // and must be there.
  CHECK(model_message(reserve(json(R"({"copies":4,"holder":"ada"})"))) ==
        "$.floor is a required member");
}

TEST_CASE("annotated values follow a context parameter") {
  const auto tools = schemacpp::bind<^^catalog::lend, Reader>();
  REQUIRE(tools.size() == 1);
  CHECK(
      tools[0].input_schema.text ==
      R"({"additionalProperties":false,"properties":{)"
      R"("days":{"description":"Days until it is due","minimum":1,"type":"integer"}},)"
      R"("required":["days"],"type":"object"})");
  const Reader reader{.name = "ada"};
  CHECK(tools[0].invoke(reader, json(R"({"days":7})"))->text == R"("ada:7")");
  CHECK(model_message(tools[0].invoke(reader, json(R"({"days":0})"))) ==
        "$.days must be at least 1");
}

TEST_CASE("annotations on any declaration of a function reach its parameters") {
  const auto tools = schemacpp::bind<^^catalog::renew>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("times":{"description":"How many times","maximum":3,"type":"integer"}},)"
        R"("required":["times"],"type":"object"})");
  CHECK(model_message(tools[0].invoke(json(R"({"times":4})"))) ==
        "$.times must be at most 3");
}

TEST_CASE("a toolbox member function's parameters are annotated the same way") {
  const auto tools = schemacpp::bind(std::make_shared<const Desk>());
  REQUIRE(tools.size() == 1);
  CHECK(
      tools[0].input_schema.text ==
      R"({"additionalProperties":false,"properties":{)"
      R"("card":{"description":"Card number","maximum":9999,"minimum":1000,"type":"integer"}},)"
      R"("required":["card"],"type":"object"})");
  CHECK(tools[0].invoke(json(R"({"card":1234})"))->text == R"("main#1234")");
  CHECK(model_message(tools[0].invoke(json(R"({"card":12})"))) ==
        "$.card must be at least 1000");
}

TEST_CASE("describe() states what bind() does of annotated parameters") {
  static constexpr auto described = schemacpp::describe<^^catalog, Reader>();
  const auto bound = schemacpp::bind<^^catalog, Reader>();
  REQUIRE(described.size() == 6);
  REQUIRE(bound.size() == described.size());
  for (std::size_t index = 0; index < bound.size(); ++index) {
    CHECK(described[index].name == bound[index].name);
    CHECK(described[index].input_schema == bound[index].input_schema.text);
  }

  static constexpr auto desk = schemacpp::describe<Desk>();
  REQUIRE(desk.size() == 1);
  CHECK(desk[0].input_schema ==
        schemacpp::bind(std::make_shared<Desk>())[0].input_schema.text);
}

TEST_CASE("the argument object of any function carries its parameters' annotations") {
  using Arguments = schemacpp::arguments_t<^^ledger::charge>;
  static constexpr std::string_view schema = schemacpp::input_schema_v<Arguments>;
  CHECK(schema == R"({"additionalProperties":false,"properties":{)"
                  R"("amount":{"minimum":0,"type":"integer"},)"
                  R"("memo":{"type":"string"}},)"
                  R"("required":["amount","memo"],"type":"object"})");

  // The member keeps the parameter's identifier; the key is the annotation's.
  auto decoded = schemacpp::decode<Arguments>(R"({"amount":40,"memo":"ab"})");
  REQUIRE(decoded.has_value());
  CHECK(decoded->cents == 40);
  CHECK(schemacpp::encode(*decoded)->text == R"({"amount":40,"memo":"ab"})");
  CHECK(schemacpp::apply<^^ledger::charge>(std::move(*decoded)) == 42);
  const auto negative = schemacpp::decode<Arguments>(R"({"amount":-1,"memo":""})");
  REQUIRE_FALSE(negative.has_value());
  CHECK(negative.error().model_message == "$.amount must be at least 0");

  // An annotation that is not schemacpp's rides along, for its own reader.
  static constexpr auto carried = member_annotation<Arguments, column>("memo");
  REQUIRE(carried.has_value());
  CHECK(carried->index == 3);
}
