// schemacpp::title on an enumerator: oneOf (single value) and items.anyOf
// (sequences), partial titles, renaming, JSON escaping, defaults, optionals,
// enum-level metadata, compositions (transparent, indirect, map, variant,
// nested sequences, tools), unchanged codec / enumerator conversions, and
// compile-time diagnostics.

#include "mentions.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using schemacpp::description;
using schemacpp::IssueKind;
using schemacpp::keyword;
using schemacpp::keyword_string;
using schemacpp::name;
using schemacpp::rename_all;
using schemacpp::skip_null;
using schemacpp::title;

// ---- Core Choice example -----------------------------------------------------

enum class Option : std::uint8_t {
  value1[[= title{"First option"}]],
  value2[[= title{"Second option"}]],
};

struct Choice {
  Option one;
  std::vector<Option> many;
  std::array<Option, 2> pair;

  bool operator==(const Choice&) const = default;
};

constexpr std::string_view option_one_of =
    R"({"oneOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"})";

constexpr std::string_view option_any_of =
    R"({"anyOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"})";

static_assert(schemacpp::schema_v<Option> == option_one_of);
static_assert(schemacpp::schema_v<std::vector<Option>> ==
              R"({"items":{"anyOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"("type":"array"})");
static_assert(schemacpp::schema_v<std::array<Option, 2>> ==
              R"({"items":{"anyOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"("maxItems":2,"minItems":2,"type":"array"})");
static_assert(schemacpp::schema_v<Choice> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("one":{"oneOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"("many":{"items":{"anyOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"("type":"array"},)"
              R"("pair":{"items":{"anyOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"("maxItems":2,"minItems":2,"type":"array"}},)"
              R"("required":["one","many","pair"],"type":"object"})");

// fields_v carries the exact same schemas as schema_v.
static_assert(schemacpp::fields_v<Choice>.size() == 3);
static_assert(schemacpp::fields_v<Choice>[0].key == "many");
static_assert(schemacpp::fields_v<Choice>[0].schema ==
              schemacpp::schema_v<std::vector<Option>>);
static_assert(schemacpp::fields_v<Choice>[1].key == "one");
static_assert(schemacpp::fields_v<Choice>[1].schema == option_one_of);
static_assert(schemacpp::fields_v<Choice>[2].key == "pair");
static_assert(schemacpp::fields_v<Choice>[2].schema ==
              schemacpp::schema_v<std::array<Option, 2>>);

// ---- Partially titled & untitled enums ---------------------------------------

enum class Partial : std::uint8_t {
  alpha[[= title{"Alpha choice"}]],
  beta,
  gamma[[= title{"Gamma choice"}]],
};

enum class Plain : std::uint8_t {
  first,
  second,
};

static_assert(schemacpp::schema_v<Partial> ==
              R"({"oneOf":[{"const":"alpha","title":"Alpha choice"},)"
              R"({"const":"beta"},{"const":"gamma","title":"Gamma choice"}],)"
              R"("type":"string"})");
static_assert(schemacpp::schema_v<std::vector<Partial>> ==
              R"({"items":{"anyOf":[{"const":"alpha","title":"Alpha choice"},)"
              R"({"const":"beta"},{"const":"gamma","title":"Gamma choice"}],)"
              R"("type":"string"},"type":"array"})");
static_assert(schemacpp::schema_v<Plain> ==
              R"({"enum":["first","second"],"type":"string"})");

// ---- Renamed enumerators + escaping + user annotations -----------------------

struct CustomNote {};

constexpr CustomNote custom_note{};

enum class[[= rename_all{schemacpp::kebab_case}]] Priority : std::uint8_t {
  low_priority[[= title{"Low priority"}]],
  high_priority[[ = name{"urgent"}, = title{"Urgent \"now\" \\ \t café"} ]],
  normal_priority[[= custom_note]],
};

static_assert(
    schemacpp::schema_v<Priority> ==
    "{\"oneOf\":[{\"const\":\"low-priority\",\"title\":\"Low priority\"},"
    "{\"const\":\"urgent\",\"title\":\"Urgent \\\"now\\\" \\\\ \\t caf\xC3\xA9\"},"
    "{\"const\":\"normal-priority\"}],\"type\":\"string\"}");

static_assert(
    schemacpp::schema_v<std::vector<Priority>> ==
    "{\"items\":{\"anyOf\":[{\"const\":\"low-priority\",\"title\":\"Low priority\"},"
    "{\"const\":\"urgent\",\"title\":\"Urgent \\\"now\\\" \\\\ \\t caf\xC3\xA9\"},"
    "{\"const\":\"normal-priority\"}],\"type\":\"string\"},\"type\":\"array\"}");

// ---- Optionals, defaults, and enum-level metadata ----------------------------

enum class[[
  = description{"Available options"}, = title{"Option list"}, = schemacpp::deprecated,
  = keyword_string{"x-group", "choices"}
]] AnnotatedOption : std::uint8_t {
  first_item[[ = name{"first"}, = title{"First item"} ]],
  second_item[[= title{"Second item"}]],
};

static_assert(schemacpp::schema_v<AnnotatedOption> ==
              R"({"deprecated":true,"description":"Available options",)"
              R"("oneOf":[{"const":"first","title":"First item"},)"
              R"({"const":"second_item","title":"Second item"}],)"
              R"("title":"Option list","type":"string","x-group":"choices"})");

static_assert(schemacpp::schema_v<std::vector<AnnotatedOption>> ==
              R"({"items":{"anyOf":[{"const":"first","title":"First item"},)"
              R"({"const":"second_item","title":"Second item"}],)"
              R"("deprecated":true,"description":"Available options",)"
              R"("title":"Option list","type":"string","x-group":"choices"},)"
              R"("type":"array"})");

struct OptionalAndDefaults {
  Option defaulted{Option::value1};
  Priority renamed_default{Priority::high_priority};
  std::optional<Option> nullable;
  [[= skip_null]] std::optional<Option> omitted;
  [[ = title{"Chosen"}, = description{"Pick an option"} ]] std::optional<Option>
      labeled{Option::value2};
  [[ = title{"Custom title"},
     = description{"Member description"} ]] AnnotatedOption overridden;
  std::vector<std::optional<Option>> nullable_list;
};

static_assert(
    schemacpp::schema_v<OptionalAndDefaults> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("defaulted":{"default":"value1","oneOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"},)"
    R"("renamed_default":{"default":"urgent",)"
    R"("oneOf":[{"const":"low-priority","title":"Low priority"},)"
    "{\"const\":\"urgent\",\"title\":\"Urgent \\\"now\\\" \\\\ \\t caf\xC3\xA9\"},"
    R"({"const":"normal-priority"}],"type":"string"},)"
    R"("nullable":{"anyOf":[{"oneOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"},{"type":"null"}]},)"
    R"("omitted":{"anyOf":[{"oneOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"},{"type":"null"}]},)"
    R"("labeled":{"anyOf":[{"oneOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"title":"Chosen","type":"string"},)"
    R"({"type":"null"}],"default":"value2","description":"Pick an option"},)"
    R"("overridden":{"deprecated":true,"description":"Member description",)"
    R"("oneOf":[{"const":"first","title":"First item"},)"
    R"({"const":"second_item","title":"Second item"}],)"
    R"("title":"Custom title","type":"string","x-group":"choices"},)"
    R"("nullable_list":{"items":{"anyOf":[{"oneOf":[{"const":"value1",)"
    R"("title":"First option"},{"const":"value2","title":"Second option"}],)"
    R"("type":"string"},{"type":"null"}]},"type":"array"}},)"
    R"("required":["nullable","overridden","nullable_list"],"type":"object"})");

// ---- Compositions: transparent, indirect, map, variant, nested sequences -----

struct[[ = schemacpp::transparent, = description{"Wrapped option"} ]] WrappedOption {
  Option value{};

  bool operator==(const WrappedOption&) const = default;
};

struct Composed {
  WrappedOption wrapped;
  std::vector<WrappedOption> wrapped_many;
  std::indirect<Option> boxed;
  std::optional<std::indirect<Option>> opt_boxed;
  std::vector<std::indirect<Option>> boxed_many;
  std::map<std::string, Option> by_name;
  std::variant<Option, std::int32_t> choice_or_code;
  std::vector<std::variant<Option, std::int32_t>> mixed_list;
  std::vector<std::vector<Option>> matrix;
};

static_assert(schemacpp::schema_v<WrappedOption> ==
              R"({"description":"Wrapped option",)"
              R"("oneOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"})");
static_assert(schemacpp::schema_v<std::vector<WrappedOption>> ==
              R"({"items":{"anyOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],)"
              R"("description":"Wrapped option","type":"string"},"type":"array"})");
static_assert(schemacpp::schema_v<std::indirect<Option>> == option_one_of);
static_assert(schemacpp::schema_v<std::vector<std::indirect<Option>>> ==
              schemacpp::schema_v<std::vector<Option>>);
static_assert(schemacpp::schema_v<std::map<std::string, Option>> ==
              R"({"additionalProperties":{"oneOf":[{"const":"value1",)"
              R"("title":"First option"},{"const":"value2","title":"Second option"}],)"
              R"("type":"string"},"type":"object"})");
static_assert(schemacpp::schema_v<std::variant<Option, std::int32_t>> ==
              R"({"anyOf":[{"oneOf":[{"const":"value1","title":"First option"},)"
              R"({"const":"value2","title":"Second option"}],"type":"string"},)"
              R"({"type":"integer"}]})");
static_assert(schemacpp::schema_v<std::vector<std::variant<Option, std::int32_t>>> ==
              R"({"items":{"anyOf":[{"oneOf":[{"const":"value1",)"
              R"("title":"First option"},{"const":"value2","title":"Second option"}],)"
              R"("type":"string"},{"type":"integer"}]},"type":"array"})");
static_assert(
    schemacpp::schema_v<std::vector<std::vector<Option>>> ==
    R"({"items":{"items":{"anyOf":[{"const":"value1","title":"First option"},)"
    R"({"const":"value2","title":"Second option"}],"type":"string"},)"
    R"("type":"array"},"type":"array"})");
static_assert(schemacpp::SupportedValue<Composed>);

// ---- Compile-time diagnostics ------------------------------------------------

enum class TwoTitles : std::uint8_t {
  first[[ = title{"One"}, = title{"Two"} ]],
};

struct HoldsTwoTitles {
  TwoTitles item{};
};

enum class TitledWithDescription : std::uint8_t {
  first[[ = title{"First"}, = description{"Extra"} ]],
};

enum class TitledWithDeprecated : std::uint8_t {
  first[[ = title{"First"}, = schemacpp::deprecated ]],
};

enum class TitledWithFormat : std::uint8_t {
  first[[ = title{"First"}, = schemacpp::format{"slug"} ]],
};

enum class TitledWithKeyword : std::uint8_t {
  first[[ = title{"First"}, = keyword{"x-a", "1"} ]],
};

struct ReservedOneOf {
  [[= keyword{"oneOf", R"([{"const":"a"}])"}]] std::string value;
};

struct ReservedConst {
  [[= keyword{"const", R"("a")"}]] std::string value;
};

struct ReservedConstString {
  [[= keyword_string{"const", "a"}]] std::string value;
};

static_assert(!schemacpp::SupportedValue<TwoTitles>);
static_assert(!schemacpp::Encodable<TwoTitles>);
static_assert(!schemacpp::Decodable<TwoTitles>);
static_assert(mentions(schemacpp::supported_value_diagnostic<TwoTitles>(),
                       "TwoTitles::first has more than one schemacpp::title "
                       "annotation"));
static_assert(mentions(schemacpp::decodable_diagnostic<HoldsTwoTitles>(),
                       "HoldsTwoTitles::item: {anonymous}::TwoTitles::first has more "
                       "than one schemacpp::title annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TitledWithDescription>(),
                       "carries schemacpp::description, which does not apply to "
                       "enumerators; an enumerator takes only schemacpp::name and "
                       "schemacpp::title"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TitledWithDeprecated>(),
                       "carries schemacpp::deprecated_t, which does not apply to "
                       "enumerators"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TitledWithFormat>(),
                       "carries schemacpp::format, which does not apply to "
                       "enumerators"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TitledWithKeyword>(),
                       "carries schemacpp::keyword, which does not apply to "
                       "enumerators"));
static_assert(mentions(schemacpp::supported_value_diagnostic<ReservedOneOf>(),
                       "carries a keyword annotation with the key \"oneOf\", which "
                       "schemacpp writes itself"));
static_assert(mentions(schemacpp::supported_value_diagnostic<ReservedConst>(),
                       "carries a keyword annotation with the key \"const\", which "
                       "schemacpp writes itself"));
static_assert(mentions(schemacpp::supported_value_diagnostic<ReservedConstString>(),
                       "carries a keyword annotation with the key \"const\", which "
                       "schemacpp writes itself"));

} // namespace

namespace choice_tools {

[[= schemacpp::tool{"Pick options"}]] inline Option pick(Option one,
                                                         std::vector<Option> many) {
  return many.empty() ? one : many.front();
}

} // namespace choice_tools

namespace {

TEST_CASE("titled enumerators encode, decode, and convert by JSON name unchanged") {
  static_assert(schemacpp::enumerators_v<Option> ==
                std::array<std::string_view, 2>{"value1", "value2"});
  static_assert(schemacpp::enumerator_name(Option::value1) == "value1");
  static_assert(schemacpp::enumerator_name(Option::value2) == "value2");
  static_assert(schemacpp::enumerator_named<Option>("value1") == Option::value1);
  static_assert(!schemacpp::enumerator_named<Option>("First option").has_value());

  static_assert(
      schemacpp::enumerators_v<Priority> ==
      std::array<std::string_view, 3>{"low-priority", "urgent", "normal-priority"});
  static_assert(schemacpp::enumerator_name(Priority::high_priority) == "urgent");
  static_assert(schemacpp::enumerator_named<Priority>("urgent") ==
                Priority::high_priority);

  const Choice original{
      .one = Option::value1,
      .many = {Option::value2, Option::value1},
      .pair = {Option::value1, Option::value2},
  };
  const auto encoded = schemacpp::encode(original);
  REQUIRE(encoded);
  CHECK(encoded->text ==
        R"({"many":["value2","value1"],"one":"value1","pair":["value1","value2"]})");

  const auto decoded = schemacpp::decode<Choice>(*encoded);
  REQUIRE(decoded);
  CHECK(*decoded == original);

  // Title text is schema-only: decoding rejects it as an unknown enumerator.
  const auto bad = schemacpp::decode<Choice>(
      R"({"many":["Second option"],"one":"First option","pair":["value1","value2"]})");
  REQUIRE_FALSE(bad);
  REQUIRE(bad.error().issues.size() == 2);
  CHECK(bad.error().issues[0].kind == IssueKind::unknown_enumerator);
  CHECK(bad.error().model_message ==
        "$.one is not a declared enumerator; must be one of: value1, value2\n"
        "$.many[0] is not a declared enumerator; must be one of: value1, value2");
}

TEST_CASE("titled enumerator schemas are valid JSON in canonical spelling") {
  for (const std::string_view schema :
       {schemacpp::schema_v<Option>, schemacpp::schema_v<Choice>,
        schemacpp::schema_v<Partial>, schemacpp::schema_v<Priority>,
        schemacpp::schema_v<AnnotatedOption>, schemacpp::schema_v<OptionalAndDefaults>,
        schemacpp::schema_v<Composed>}) {
    CAPTURE(schema);
    const auto parsed = schemacpp::JsonView::parse(schema);
    REQUIRE(parsed);
    // Sorting the properties moves text and changes none of it.
    CHECK(std::ranges::is_permutation(parsed->to_json().text, schema));
  }
}

TEST_CASE("titled enumerators work in tool parameter and output schemas") {
  const auto tools = schemacpp::bind<^^choice_tools>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("one":)" +
            std::string{option_one_of} + R"(,"many":{"items":)" +
            std::string{option_any_of} +
            R"(,"type":"array"}},"required":["one","many"],"type":"object"})");
  REQUIRE(tools[0].output_schema);
  CHECK(tools[0].output_schema->text == option_one_of);

  const auto result = tools[0].invoke(R"({"many":["value2"],"one":"value1"})");
  REQUIRE(result);
  CHECK(result->text == R"("value2")");
}

TEST_CASE("transparent wrapper over a titled enum round-trips cleanly") {
  const WrappedOption wrapped{.value = Option::value2};
  const auto encoded = schemacpp::encode(wrapped);
  REQUIRE(encoded);
  CHECK(encoded->text == R"("value2")");
  const auto decoded = schemacpp::decode<WrappedOption>(*encoded);
  REQUIRE(decoded);
  CHECK(*decoded == wrapped);
}

} // namespace
