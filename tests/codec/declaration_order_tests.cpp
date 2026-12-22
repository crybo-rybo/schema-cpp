// A schema lists an object's properties in the order the members are declared,
// because a model writes them in the order it reads them. encode() sorts the keys
// of whatever it writes, a schema held in a Json included, so a schema that goes
// into a larger document keeps its order only when it is written verbatim.

#include <catch2/catch_test_macros.hpp>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <string>
#include <string_view>

namespace declaration_order {

// The model is to reason before it answers.
struct Verdict {
  std::string reasoning;
  std::string answer;
};

constexpr std::string_view verdict_schema =
    R"({"additionalProperties":false,"properties":{)"
    R"("reasoning":{"type":"string"},"answer":{"type":"string"}},)"
    R"("required":["reasoning","answer"],"type":"object"})";

static_assert(schemacpp::schema_v<Verdict> == verdict_schema);

[[= schemacpp::tool{"Record a verdict"}]] inline void record(Verdict verdict) {
  static_cast<void>(verdict);
}

// A tool as a host lists it for a model.
struct ListedTool {
  std::string name;
  schemacpp::Json input_schema;
};

} // namespace declaration_order

TEST_CASE("encode sorts keys, whatever order the schema lists them in") {
  using declaration_order::Verdict;
  const auto encoded = schemacpp::encode(Verdict{.reasoning = "r", .answer = "a"});
  REQUIRE(encoded);
  CHECK(encoded->text == R"({"answer":"a","reasoning":"r"})");
}

TEST_CASE("a schema in a larger document keeps its order when written verbatim") {
  using namespace declaration_order;
  const auto tools = schemacpp::bind<^^record>();
  REQUIRE(tools.size() == 1);
  const ListedTool listed{.name = tools[0].name, .input_schema = tools[0].input_schema};

  const std::string kept =
      R"({"input_schema":)" + std::string{verdict_schema} + R"(,"name":"record"})";
  const auto verbatim = schemacpp::encode_verbatim(listed);
  REQUIRE(verbatim);
  CHECK(verbatim->text == kept);
  const auto chosen =
      schemacpp::encode(listed, {.json = schemacpp::JsonSpelling::verbatim});
  REQUIRE(chosen);
  CHECK(chosen->text == kept);

  // Plain encode() sorts the properties, and the model would answer first.
  const auto sorted = schemacpp::encode(listed);
  REQUIRE(sorted);
  CHECK(sorted->text ==
        R"({"input_schema":{"additionalProperties":false,"properties":{)"
        R"("answer":{"type":"string"},"reasoning":{"type":"string"}},)"
        R"("required":["reasoning","answer"],"type":"object"},"name":"record"})");
}
