// JsonObject and JsonArray constrain raw JSON boundary values to objects and
// arrays across decoding (text and JsonView), encoding (canonical and verbatim),
// validation, schemas, containers, variants, patches, and tools.

#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace json_kind_tests {

using schemacpp::JsonArray;
using schemacpp::JsonObject;

struct McpTool {
  std::string name;
  [[= schemacpp::description{"Tool parameter schema"}]][[= schemacpp::keyword{
      "examples", R"([{"type":"object"}])"}]] JsonObject input_schema;
  [[= schemacpp::skip_null]] std::optional<JsonObject> output_schema{};
  [[= schemacpp::default_on_error]] JsonObject meta{};
  [[= schemacpp::default_on_error]] JsonArray tags{};
};

struct Containers {
  std::vector<JsonObject> objects{};
  std::map<std::string, JsonArray> arrays{};
  std::tuple<JsonObject, JsonArray> pair{};
  std::optional<JsonArray> optional_array{};
  std::indirect<JsonObject> boxed{};
};

struct[[= schemacpp::transparent]] SchemaDoc {
  JsonObject raw{};
};

struct PlainObj {
  int x{};
};

inline void corrupt_object(JsonObject& obj) { obj.text = "{"; }

struct NormalizedObject {
  [[
    = schemacpp::normalize<&corrupt_object>, = schemacpp::default_on_error
  ]] JsonObject meta{};
};

// Concept checks.
static_assert(schemacpp::SupportedValue<JsonObject>);
static_assert(schemacpp::SupportedValue<JsonArray>);
static_assert(schemacpp::Encodable<JsonObject>);
static_assert(schemacpp::Encodable<JsonArray>);
static_assert(schemacpp::Decodable<JsonObject>);
static_assert(schemacpp::Decodable<JsonArray>);
static_assert(schemacpp::SupportedValue<McpTool>);
static_assert(schemacpp::SupportedValue<Containers>);
static_assert(schemacpp::SupportedValue<SchemaDoc>);
static_assert(
    schemacpp::SupportedValue<std::variant<JsonObject, JsonArray, std::string>>);
static_assert(!schemacpp::ToolArguments<JsonObject>);
static_assert(!schemacpp::ToolArguments<JsonArray>);
static_assert(schemacpp::ToolArguments<McpTool>);

// Variants reject conflicting object/array kinds just like maps and vectors.
static_assert(!schemacpp::SupportedValue<std::variant<JsonObject, PlainObj>>);
static_assert(!schemacpp::SupportedValue<std::variant<JsonArray, std::vector<int>>>);
static_assert(mentions(
    schemacpp::supported_value_diagnostic<std::variant<JsonObject, PlainObj>>(),
    "share the JSON kind object"));
static_assert(mentions(
    schemacpp::supported_value_diagnostic<std::variant<JsonArray, std::vector<int>>>(),
    "share the JSON kind array"));

// Reserved "type" keyword still cannot be shadowed on JsonObject / JsonArray.
struct ShadowType {
  [[= schemacpp::keyword{"type", R"("object")"}]] JsonObject schema;
};
static_assert(!schemacpp::SupportedValue<ShadowType>);
static_assert(mentions(schemacpp::supported_value_diagnostic<ShadowType>(),
                       "cannot replace a generated keyword"));

// Both types always participate in validate().
static_assert(schemacpp::detail::has_checks_v<JsonObject>);
static_assert(schemacpp::detail::has_checks_v<JsonArray>);

// Schema checks: schema_v, input_schema_v, fields_v.
static_assert(schemacpp::schema_v<JsonObject> == R"({"type":"object"})");
static_assert(schemacpp::schema_v<JsonArray> == R"({"type":"array"})");
static_assert(schemacpp::schema_v<std::optional<JsonObject>> ==
              R"({"anyOf":[{"type":"object"},{"type":"null"}]})");
static_assert(schemacpp::schema_v<std::optional<JsonArray>> ==
              R"({"anyOf":[{"type":"array"},{"type":"null"}]})");
static_assert(schemacpp::schema_v<std::vector<JsonObject>> ==
              R"({"items":{"type":"object"},"type":"array"})");
static_assert(schemacpp::schema_v<std::map<std::string, JsonArray>> ==
              R"({"additionalProperties":{"type":"array"},"type":"object"})");
static_assert(schemacpp::schema_v<std::variant<JsonObject, JsonArray>> ==
              R"({"anyOf":[{"type":"object"},{"type":"array"}]})");
static_assert(schemacpp::schema_v<SchemaDoc> == R"({"type":"object"})");

static_assert(schemacpp::input_schema_v<McpTool> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("name":{"type":"string"},)"
              R"("input_schema":{"description":"Tool parameter schema",)"
              R"("examples":[{"type":"object"}],"type":"object"},)"
              R"("output_schema":{"anyOf":[{"type":"object"},{"type":"null"}]},)"
              R"("meta":{"type":"object"},)"
              R"("tags":{"type":"array"}},)"
              R"("required":["name","input_schema"],"type":"object"})");

static_assert(schemacpp::fields_v<McpTool>[0].key == "input_schema");
static_assert(schemacpp::fields_v<McpTool>[0].schema ==
              R"({"description":"Tool parameter schema",)"
              R"("examples":[{"type":"object"}],"type":"object"})");
static_assert(schemacpp::fields_v<McpTool>[1].key == "meta");
static_assert(schemacpp::fields_v<McpTool>[1].schema == R"({"type":"object"})");
static_assert(schemacpp::fields_v<McpTool>[4].key == "tags");
static_assert(schemacpp::fields_v<McpTool>[4].schema == R"({"type":"array"})");

// Recursive template using JsonObject/JsonArray gets deterministic $defs names.
template <typename Value> struct Node {
  Value payload{};
  std::vector<Node> children{};
};
static_assert(schemacpp::SupportedValue<Node<JsonObject>>);
static_assert(schemacpp::SupportedValue<Node<JsonArray>>);

namespace tool_ns {

[[= schemacpp::tool{"Echo typed raw JSON values"}]] JsonObject
    echo_schema([[= schemacpp::description{"Schema object"}]] JsonObject schema,
                [[= schemacpp::skip_null]] std::optional<JsonArray> filters) {
  static_cast<void>(filters);
  return schema;
}

} // namespace tool_ns

template <typename Type>
schemacpp::Result<Type> decode_both(const std::string_view text,
                                    const schemacpp::DecodeOptions& options,
                                    const bool from_view) {
  if (!from_view) {
    return schemacpp::decode<Type>(text, options);
  }
  const auto parsed = schemacpp::JsonView::parse(text);
  REQUIRE(parsed);
  return schemacpp::decode<Type>(*parsed, options);
}

} // namespace json_kind_tests

TEST_CASE("JsonObject and JsonArray accept their kind and reject all others") {
  using namespace json_kind_tests;

  for (const bool from_view : {false, true}) {
    CAPTURE(from_view);

    const auto obj =
        decode_both<JsonObject>(R"(  { "b" : 1 , "a" : 2.50 }  )", {}, from_view);
    REQUIRE(obj);
    CHECK(obj->text == R"({ "b" : 1 , "a" : 2.50 })");

    const auto arr =
        decode_both<JsonArray>(R"(  [ 1.00 , "x" , null ]  )", {}, from_view);
    REQUIRE(arr);
    CHECK(arr->text == R"([ 1.00 , "x" , null ])");

    for (const std::string_view wrong :
         {"null", "true", "42", "3.14", R"("hello")", "[]", "[1,2]"}) {
      CAPTURE(wrong);
      const auto bad = decode_both<JsonObject>(wrong, {}, from_view);
      REQUIRE_FALSE(bad);
      REQUIRE(bad.error().issues.size() == 1);
      CHECK(bad.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
      CHECK(bad.error().issues[0].path.empty());
      CHECK(bad.error().issues[0].reason == "must be an object");
    }

    for (const std::string_view wrong :
         {"null", "false", "-7", "1.5", R"("hello")", "{}", R"({"a":1})"}) {
      CAPTURE(wrong);
      const auto bad = decode_both<JsonArray>(wrong, {}, from_view);
      REQUIRE_FALSE(bad);
      REQUIRE(bad.error().issues.size() == 1);
      CHECK(bad.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
      CHECK(bad.error().issues[0].path.empty());
      CHECK(bad.error().issues[0].reason == "must be an array");
    }
  }
}

TEST_CASE(
    "JsonObject and JsonArray report paths in models, optionals, and containers") {
  using namespace json_kind_tests;

  for (const bool from_view : {false, true}) {
    CAPTURE(from_view);

    const auto bad_model = decode_both<McpTool>(
        R"({"name":"search","input_schema":[1,2],"output_schema":"nope"})", {},
        from_view);
    REQUIRE_FALSE(bad_model);
    REQUIRE(bad_model.error().issues.size() == 2);
    CHECK(bad_model.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
    CHECK(schemacpp::json_path(bad_model.error().issues[0].path) == "$.input_schema");
    CHECK(bad_model.error().issues[0].reason == "must be an object");
    CHECK(bad_model.error().issues[1].kind == schemacpp::IssueKind::wrong_type);
    CHECK(schemacpp::json_path(bad_model.error().issues[1].path) == "$.output_schema");

    const auto null_opt = decode_both<McpTool>(
        R"({"name":"search","input_schema":{"type":"object"},"output_schema":null})",
        {}, from_view);
    REQUIRE(null_opt);
    CHECK_FALSE(null_opt->output_schema.has_value());
    CHECK(null_opt->meta.text == "{}");
    CHECK(null_opt->tags.text == "[]");

    const auto bad_containers = decode_both<Containers>(
        R"({"objects":[{},"bad"],"arrays":{"k":{}},"pair":[[],{}],)"
        R"("optional_array":123,"boxed":null})",
        {}, from_view);
    REQUIRE_FALSE(bad_containers);
    REQUIRE(bad_containers.error().issues.size() == 6);
    CHECK(schemacpp::json_path(bad_containers.error().issues[0].path) ==
          "$.objects[1]");
    CHECK(schemacpp::json_path(bad_containers.error().issues[1].path) == "$.arrays.k");
    CHECK(schemacpp::json_path(bad_containers.error().issues[2].path) == "$.pair[0]");
    CHECK(schemacpp::json_path(bad_containers.error().issues[3].path) == "$.pair[1]");
    CHECK(schemacpp::json_path(bad_containers.error().issues[4].path) ==
          "$.optional_array");
    CHECK(schemacpp::json_path(bad_containers.error().issues[5].path) == "$.boxed");
  }
}

TEST_CASE("JsonObject and JsonArray honor canonicalize_json, default_on_error, and "
          "coerce_structures") {
  using namespace json_kind_tests;

  const schemacpp::DecodeOptions canonical{.canonicalize_json = true};
  const auto decoded = schemacpp::decode<McpTool>(
      R"({"name":"t","input_schema":{ "z" : 1.00 , "a" : 2 },)"
      R"("meta":[1,2],"tags":{"not":"array"}})",
      canonical);
  REQUIRE(decoded);
  CHECK(decoded->input_schema.text == R"({"a":2,"z":1})");
  // default_on_error falls back to the valid empty object/array initializers.
  CHECK(decoded->meta.text == "{}");
  CHECK(decoded->tags.text == "[]");

  const schemacpp::DecodeOptions coerce{.coerce_structures = true};
  const auto coerced = schemacpp::decode<McpTool>(
      R"({"name":"t","input_schema":"{\"b\":1,\"a\":2}","tags":"[1, 2]"})", coerce);
  REQUIRE(coerced);
  CHECK(coerced->input_schema.text == R"({"b":1,"a":2})");
  CHECK(coerced->tags.text == "[1, 2]");
}

TEST_CASE("JsonObject and JsonArray in each spelling, and checked") {
  using namespace json_kind_tests;

  const McpTool tool{
      .name = "t",
      .input_schema = JsonObject{R"({ "z" : 1.00 , "a" : 2 })"},
      .tags = JsonArray{R"([ 1.00 , 2 ])"},
  };

  const auto compact = schemacpp::encode(tool);
  REQUIRE(compact);
  CHECK(compact->text ==
        R"({"input_schema":{"z":1.00,"a":2},"meta":{},"name":"t","tags":[1.00,2]})");

  const auto canonical =
      schemacpp::encode(tool, {.json = schemacpp::JsonSpelling::canonical});
  REQUIRE(canonical);
  CHECK(canonical->text ==
        R"({"input_schema":{"a":2,"z":1},"meta":{},"name":"t","tags":[1,2]})");

  const auto verbatim =
      schemacpp::encode(tool, {.json = schemacpp::JsonSpelling::verbatim});
  REQUIRE(verbatim);
  CHECK(verbatim->text ==
        R"({"input_schema":{ "z" : 1.00 , "a" : 2 },"meta":{},"name":"t",)"
        R"("tags":[ 1.00 , 2 ]})");

  CHECK(schemacpp::validate(tool));
  const auto checked_verbatim = schemacpp::encode(
      tool, {.json = schemacpp::JsonSpelling::verbatim, .validate = true});
  REQUIRE(checked_verbatim);
  CHECK(checked_verbatim->text == verbatim->text);

  // The wrong kind fails validate(), and encode() in every spelling.
  const McpTool wrong_kind{
      .name = "t",
      .input_schema = JsonObject{"[1,2]"},
      .tags = JsonArray{R"({"a":1})"},
  };
  const auto invalid = schemacpp::validate(wrong_kind);
  REQUIRE_FALSE(invalid);
  REQUIRE(invalid.error().issues.size() == 2);
  CHECK(invalid.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
  CHECK(schemacpp::json_path(invalid.error().issues[0].path) == "$.input_schema");
  CHECK(invalid.error().issues[0].reason == "must be an object");
  CHECK(invalid.error().issues[1].kind == schemacpp::IssueKind::wrong_type);
  CHECK(schemacpp::json_path(invalid.error().issues[1].path) == "$.tags");
  CHECK(invalid.error().issues[1].reason == "must be an array");

  const auto bad_encode = schemacpp::encode(wrong_kind);
  REQUIRE_FALSE(bad_encode);
  CHECK(bad_encode.error().message == "$.input_schema must be an object");
  CHECK(bad_encode.error().issues.empty());

  const auto bad_verbatim =
      schemacpp::encode(wrong_kind, {.json = schemacpp::JsonSpelling::verbatim});
  REQUIRE_FALSE(bad_verbatim);
  CHECK(bad_verbatim.error().message == "$.input_schema must be an object");
  CHECK(bad_verbatim.error().issues.empty());

  const auto bad_checked = schemacpp::encode(wrong_kind, {.validate = true});
  REQUIRE_FALSE(bad_checked);
  CHECK(bad_checked.error().issues == invalid.error().issues);

  // Invalid JSON reports invalid_json in validate() and fails encoding.
  const McpTool malformed{.name = "t", .input_schema = JsonObject{"{"}};
  const auto bad_json = schemacpp::validate(malformed);
  REQUIRE_FALSE(bad_json);
  REQUIRE(bad_json.error().issues.size() == 1);
  CHECK(bad_json.error().issues[0].kind == schemacpp::IssueKind::invalid_json);
  CHECK(schemacpp::json_path(bad_json.error().issues[0].path) == "$.input_schema");
  CHECK_FALSE(schemacpp::encode(malformed));
  CHECK_FALSE(
      schemacpp::encode(malformed, {.json = schemacpp::JsonSpelling::verbatim}));

  // encode_into handles aliasing the destination buffer.
  JsonObject aliased{.text = R"({"a":1})"};
  CHECK(schemacpp::encode_into(aliased, aliased.text));
  CHECK(aliased.text == R"({"a":1}{"a":1})");
}

TEST_CASE("JsonObject and JsonArray work in variants, patches, and bound tools") {
  using namespace json_kind_tests;

  using Payload = std::variant<JsonObject, JsonArray, std::string>;
  const auto v_obj = schemacpp::decode<Payload>(R"({"b":1,"a":2})");
  REQUIRE(v_obj);
  REQUIRE(std::holds_alternative<JsonObject>(*v_obj));
  CHECK(std::get<JsonObject>(*v_obj).text == R"({"b":1,"a":2})");

  const auto v_arr = schemacpp::decode<Payload>("[1, 2]");
  REQUIRE(v_arr);
  REQUIRE(std::holds_alternative<JsonArray>(*v_arr));
  CHECK(std::get<JsonArray>(*v_arr).text == "[1, 2]");

  // Patches diff by text and validate before applying.
  McpTool model{.name = "a", .input_schema = JsonObject{R"({"x":1})"}};
  McpTool updated = model;
  updated.input_schema.text = R"({"x":2})";
  auto patch = schemacpp::diff(model, updated);
  REQUIRE(patch.input_schema.has_value());
  CHECK(schemacpp::apply_patch(model, patch));
  CHECK(model.input_schema.text == R"({"x":2})");

  schemacpp::patch_t<McpTool> bad_patch{};
  bad_patch.input_schema = JsonObject{"[]"};
  CHECK_FALSE(schemacpp::apply_patch(model, bad_patch));
  CHECK(model.input_schema.text == R"({"x":2})");

  // Bound tool parameters and results.
  auto tools = schemacpp::bind<^^tool_ns>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("schema":{"description":"Schema object","type":"object"},)"
        R"("filters":{"anyOf":[{"type":"array"},{"type":"null"}]}},)"
        R"("required":["schema"],"type":"object"})");
  REQUIRE(tools[0].output_schema.has_value());
  CHECK(tools[0].output_schema->text == R"({"type":"object"})");

  const auto ok = tools[0].invoke(R"({"schema":{"type":"object"},"filters":[1,2]})");
  REQUIRE(ok);
  CHECK(ok->text == R"({"type":"object"})");

  const auto err = tools[0].invoke(R"({"schema":[],"filters":{}})");
  REQUIRE_FALSE(err);
  REQUIRE(err.error().issues.size() == 2);
  CHECK(schemacpp::json_path(err.error().issues[0].path) == "$.schema");
  CHECK(err.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
  CHECK(schemacpp::json_path(err.error().issues[1].path) == "$.filters");
  CHECK(err.error().issues[1].kind == schemacpp::IssueKind::wrong_type);
}

TEST_CASE("default_on_error recovers non-duplicate invalid_json under "
          "reject_duplicate_keys") {
  using namespace json_kind_tests;

  for (const bool reject_duplicates : {false, true}) {
    CAPTURE(reject_duplicates);
    int recoveries = 0;
    const schemacpp::DecodeOptions options{.reject_duplicate_keys = reject_duplicates};
    const auto decoded = schemacpp::decode<NormalizedObject>(
        R"({"meta":{}})", options, [&](const schemacpp::Error& error) {
          ++recoveries;
          REQUIRE(error.issues.size() == 1);
          CHECK(error.issues[0].kind == schemacpp::IssueKind::invalid_json);
          CHECK(schemacpp::json_path(error.issues[0].path) == "$.meta");
        });
    REQUIRE(decoded);
    CHECK(decoded->meta.text == "{}");
    CHECK(recoveries == 1);
  }

  // A real duplicate key inside a coerced object still bypasses default_on_error.
  int duplicate_recoveries = 0;
  const schemacpp::DecodeOptions strict_coerce{
      .coerce_structures = true,
      .reject_duplicate_keys = true,
  };
  const auto duplicate = schemacpp::decode<McpTool>(
      R"({"name":"t","input_schema":{},"meta":"{\"a\":1,\"a\":2}"})", strict_coerce,
      [&](const schemacpp::Error&) { ++duplicate_recoveries; });
  REQUIRE_FALSE(duplicate);
  CHECK(duplicate_recoveries == 0);
  REQUIRE(duplicate.error().issues.size() == 1);
  CHECK(duplicate.error().issues[0].kind == schemacpp::IssueKind::invalid_json);
  CHECK(schemacpp::json_path(duplicate.error().issues[0].path) == "$.meta");
}
