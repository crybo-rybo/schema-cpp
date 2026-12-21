// Tools that take and return a Json: the parameter lists the empty schema and
// receives the source text of the argument, and a returned Json reaches the
// caller as the tool wrote it.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace document_tools {

using schemacpp::Json;

struct Stored {
  Json document;
  std::size_t revision{};
};

// The text the tool received, so a test can read it back as a JSON string.
[[= schemacpp::tool{"Store a document"}]] inline std::string store(Json document) {
  return document.text;
}

[[= schemacpp::tool{"Return a document as it is"}]] inline Json forward(Json document) {
  return document;
}

[[= schemacpp::tool{"Return a stored document"}]] inline Json load() {
  return Json{.text = R"({ "title" : "Draft", "pages" : 2 })"};
}

[[= schemacpp::tool{"Wrap a document"}]] inline Stored wrap(Json document,
                                                            std::size_t revision) {
  return Stored{.document = std::move(document), .revision = revision};
}

[[= schemacpp::tool{"Find a document"}]] inline schemacpp::Result<Json>
    find(std::string id) {
  if (id.empty()) {
    return std::unexpected(schemacpp::tool_error("no document has an empty id"));
  }
  return Json{.text = R"({"id":")" + id + R"("})"};
}

[[= schemacpp::tool{"Tag a document"}]] inline std::string
    tag(std::optional<Json> label, std::vector<Json> parts) {
  return (label ? label->text : std::string{"none"}) + "/" +
         std::to_string(parts.size());
}

[[= schemacpp::tool{"Return text that is not JSON"}]] inline Json broken() {
  return Json{.text = "{"};
}

} // namespace document_tools

namespace {

[[nodiscard]] schemacpp::Json document_json(const std::string_view text) {
  return schemacpp::Json{.text = std::string{text}};
}

} // namespace

static_assert(schemacpp::tools_diagnostic<^^document_tools>().empty());

TEST_CASE("a tool with a Json parameter lists the empty schema for it") {
  const auto tools = schemacpp::bind<^^document_tools>();
  REQUIRE(tools.size() == 7);

  CHECK(
      tools[0].input_schema.text ==
      R"({"additionalProperties":false,"properties":{"document":{}},"required":["document"],"type":"object"})");
  CHECK(tools[3].input_schema.text ==
        R"({"additionalProperties":false,"properties":{"document":{},"revision":{)"
        R"("minimum":0,"type":"integer"}},)"
        R"("required":["document","revision"],"type":"object"})");
  CHECK(tools[5].input_schema.text ==
        R"({"additionalProperties":false,"properties":{"label":{"anyOf":[{},)"
        R"({"type":"null"}]},"parts":{"items":{},"type":"array"}},)"
        R"("required":["label","parts"],"type":"object"})");
}

TEST_CASE("a Json parameter receives the source text of its argument") {
  const auto tools = schemacpp::bind<^^document_tools>();

  const auto stored =
      tools[0].invoke(document_json(R"({"document":{"b":[1, 2.50],"a":null}})"));
  REQUIRE(stored);
  CHECK(stored->text == R"("{\"b\":[1, 2.50],\"a\":null}")");

  // Any JSON value is a document, as the empty schema says.
  const auto scalar = tools[0].invoke(document_json(R"({"document":"plain"})"));
  REQUIRE(scalar);
  CHECK(scalar->text == R"("\"plain\"")");

  const auto missing = tools[0].invoke(document_json("{}"));
  REQUIRE_FALSE(missing);
  CHECK(missing.error().model_message == "$.document is a required member");

  const auto tagged =
      tools[5].invoke(document_json(R"({"label":null,"parts":[1,"two",{"n":3}]})"));
  REQUIRE(tagged);
  CHECK(tagged->text == R"("none/3")");
  const auto labelled = tools[5].invoke(document_json(R"({"label":[ 1 ],"parts":[]})"));
  REQUIRE(labelled);
  CHECK(labelled->text == R"("[ 1 ]/0")");
}

TEST_CASE("a tool returns a Json, or an aggregate holding one, as it wrote it") {
  const auto tools = schemacpp::bind<^^document_tools>();

  const auto forwarded = tools[1].invoke(
      document_json(R"({"document":{"z":123456789012345678901234567890,"a":2.50}})"));
  REQUIRE(forwarded);
  CHECK(forwarded->text == R"({"z":123456789012345678901234567890,"a":2.50})");

  // The tool's own text, whitespace and key order included.
  const auto loaded = tools[2].invoke(document_json("{}"));
  REQUIRE(loaded);
  CHECK(loaded->text == R"({ "title" : "Draft", "pages" : 2 })");

  const auto wrapped =
      tools[3].invoke(document_json(R"({"document":[true],"revision":4})"));
  REQUIRE(wrapped);
  CHECK(wrapped->text == R"({"document":[true],"revision":4})");

  const auto found = tools[4].invoke(document_json(R"({"id":"a1"})"));
  REQUIRE(found);
  CHECK(found->text == R"({"id":"a1"})");
  const auto refused = tools[4].invoke(document_json(R"({"id":""})"));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().model_message == "no document has an empty id");
}

TEST_CASE("a returned Json that is not JSON is a host-side failure") {
  const auto tools = schemacpp::bind<^^document_tools>();

  const auto broken = tools[6].invoke(document_json("{}"));
  REQUIRE_FALSE(broken);
  CHECK(broken.error().message == "$ is not valid JSON");
  CHECK(broken.error().model_message.empty());
  CHECK(broken.error().issues.empty());
}

TEST_CASE("a typed handler takes and returns a Json") {
  const auto handler = schemacpp::bind_handler<document_tools::Stored>(
      [](document_tools::Stored stored) { return std::move(stored.document); });

  const auto document =
      handler(document_json(R"({"document":{"k": "v"},"revision":1})"));
  REQUIRE(document);
  CHECK(document->text == R"({"k": "v"})");
}

TEST_CASE("bound tools honor DecodeOptions::canonicalize_json") {
  constexpr schemacpp::DecodeOptions canonical{.canonicalize_json = true};
  constexpr schemacpp::DecodeOptions unique_canonical{.reject_duplicate_keys = true,
                                                      .canonicalize_json = true};
  constexpr std::string_view input =
      R"({"document":{"z": [1, 2.50], "a": "\u0041", "dup": 1, "dup": 2}})";
  constexpr std::string_view expected_doc = R"({"a":"A","dup":2,"z":[1,2.5]})";
  const auto parsed = schemacpp::JsonView::parse(input);
  REQUIRE(parsed);

  const auto bound = schemacpp::bind<^^document_tools>(canonical);
  const auto text_res = bound[1].invoke(input);
  const auto view_res = bound[1].invoke(*parsed);
  REQUIRE(text_res);
  REQUIRE(view_res);
  CHECK(text_res->text == expected_doc);
  CHECK(view_res->text == expected_doc);

  const auto handler = schemacpp::bind_handler<document_tools::Stored>(
      [](document_tools::Stored stored) { return std::move(stored.document); },
      canonical);
  const auto tool = schemacpp::make_tool<document_tools::Stored>(
      "echo_doc", "Echo document",
      [](document_tools::Stored stored) { return std::move(stored.document); },
      canonical);
  constexpr std::string_view stored_input =
      R"({"document":{"b": 2.0, "a": 1},"revision":1})";
  const auto stored_view = schemacpp::JsonView::parse(stored_input);
  REQUIRE(stored_view);
  CHECK(handler(stored_input)->text == R"({"a":1,"b":2})");
  CHECK(handler(*stored_view)->text == R"({"a":1,"b":2})");
  CHECK(tool.invoke(stored_input)->text == R"({"a":1,"b":2})");
  CHECK(tool.invoke(*stored_view)->text == R"({"a":1,"b":2})");

  const auto strict = schemacpp::bind<^^document_tools>(unique_canonical);
  const auto text_dup = strict[1].invoke(input);
  const auto view_dup = strict[1].invoke(*parsed);
  REQUIRE_FALSE(text_dup);
  REQUIRE_FALSE(view_dup);
  CHECK(text_dup.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(view_dup.error().stage == schemacpp::ErrorStage::arguments);
}

TEST_CASE(
    "rvalue Json results move without copying and lvalue Json calls preserve input") {
  schemacpp::Json large{.text = R"(")" + std::string(4096, 'a') + R"(")"};
  const void* const returned_ptr = large.text.data();
  const auto moved = schemacpp::encode_tool_result(std::move(large));
  REQUIRE(moved);
  CHECK(moved->text.data() == returned_ptr);

  const schemacpp::Json kept{.text = R"({"document":1})"};
  const auto tools = schemacpp::bind<^^document_tools>();
  const auto forwarded = tools[1].invoke(kept);
  REQUIRE(forwarded);
  CHECK(forwarded->text == "1");
  CHECK(kept.text == R"({"document":1})");

  const void* seen_ptr = nullptr;
  const schemacpp::ToolFunction<> raw_handler =
      [&seen_ptr](schemacpp::Json arguments) -> schemacpp::Result<schemacpp::Json> {
    seen_ptr = arguments.text.data();
    return arguments;
  };
  schemacpp::Json payload{.text = std::string(4096, 'b')};
  const void* const payload_ptr = payload.text.data();
  const auto raw_res = raw_handler(std::move(payload));
  REQUIRE(raw_res);
  CHECK(seen_ptr == payload_ptr);
}
