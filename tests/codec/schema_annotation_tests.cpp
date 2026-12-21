// Class and scoped-enum descriptions, plus first-class format and deprecated
// schema annotations across members, optionals, indirects, classes, enums,
// recursive definitions, and tool parameters.

#include "mentions.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

constexpr std::string_view address_summary = "A postal address";

struct[[
  = schemacpp::description_of<address_summary>(),
  = schemacpp::title{"Postal address"}
]] Address {
  std::string city;
};

struct[[= schemacpp::description{"A node in a comment tree"}]] TreeNode {
  std::string body;
  std::vector<TreeNode> replies;
};

enum class[[
  = schemacpp::description{"Temperature unit"},
  = schemacpp::title{"Unit"}
]] Unit : std::uint8_t {
  celsius,
  fahrenheit,
};

enum class[[
  = schemacpp::deprecated,
  = schemacpp::keyword_string{"x-since", "0.1"}
]] LegacyMode : std::uint8_t {
  basic,
  verbose,
};

struct[[= schemacpp::deprecated]] LegacyHeader {
  [[ = schemacpp::format{"date-time"},
     = schemacpp::description{"Timestamp"} ]] std::string sent_at;
  [[= schemacpp::deprecated]] std::optional<std::string> token;
  [[= schemacpp::format{"uri"}]] std::optional<std::indirect<std::string>> homepage;
};

struct Order {
  Address shipping;
  [[= schemacpp::description{"Where to send the invoice"}]] Address billing;
  std::optional<Address> backup;
  Unit unit;
  [[= schemacpp::description{"Display unit"}]] Unit display_unit;
  LegacyMode mode;
};

struct[[= schemacpp::description{"Duplicate"}]][[= schemacpp::description{"Again"}]]
    DoubleDescribedClass {
  int x{};
};

enum class[[= schemacpp::description{"First"}]]
          [[= schemacpp::description{"Second"}]] DoubleDescribedEnum : std::uint8_t {
            a,
          };

struct DoubleFormat {
  [[ = schemacpp::format{"date"}, = schemacpp::format{"date-time"} ]] std::string ts;
};

struct DoubleDeprecated {
  [[ = schemacpp::deprecated, = schemacpp::deprecated ]] std::string old_field;
};

struct InvalidDescription {
  [[= schemacpp::description{"\xff"}]] int value;
};

// Schema-only failures must not poison the cached codec checks.
static_assert(schemacpp::Encodable<InvalidDescription>);
static_assert(schemacpp::Decodable<InvalidDescription>);
static_assert(mentions(schemacpp::supported_value_diagnostic<InvalidDescription>(),
                       "value: schemacpp::description contains invalid UTF-8"));

// An input key that is not UTF-8 can never match. Encoding never writes it.
struct InvalidAlias {
  [[= schemacpp::alias{"\xff"}]] int value;
};
static_assert(!schemacpp::Decodable<InvalidAlias>);
static_assert(schemacpp::Encodable<InvalidAlias>);
static_assert(mentions(schemacpp::decodable_diagnostic<InvalidAlias>(),
                       "value: schemacpp::alias contains invalid UTF-8"));

struct DoubleDescribedMember {
  [[= schemacpp::description{"First description"}]]
      [[= schemacpp::description{"Duplicate description"}]] int value{};
};

} // namespace

namespace format_tools {

[[= schemacpp::tool{"Schedule a reminder"}]] inline std::string remind(
    [[= schemacpp::format{"date-time"}]] std::string when,
    [[= schemacpp::deprecated]] std::optional<std::string> channel = std::nullopt) {
  return channel ? when + ":" + *channel : when;
}

} // namespace format_tools

namespace {

TEST_CASE("classes and scoped enums emit their own descriptions and metadata") {
  CHECK(schemacpp::schema_v<Address> ==
        R"({"additionalProperties":false,"description":"A postal address",)"
        R"("properties":{"city":{"type":"string"}},"required":["city"],)"
        R"("title":"Postal address","type":"object"})");

  CHECK(schemacpp::schema_v<Unit> ==
        R"({"description":"Temperature unit","enum":["celsius","fahrenheit"],)"
        R"("title":"Unit","type":"string"})");

  CHECK(schemacpp::schema_v<LegacyMode> ==
        R"({"deprecated":true,"enum":["basic","verbose"],"type":"string",)"
        R"("x-since":"0.1"})");

  CHECK(schemacpp::schema_v<TreeNode> ==
        R"({"additionalProperties":false,"description":"A node in a comment tree",)"
        R"("properties":{"body":{"type":"string"},)"
        R"("replies":{"items":{"$ref":"#"},"type":"array"}},)"
        R"("required":["body","replies"],"type":"object"})");
}

TEST_CASE("member descriptions override class and enum descriptions") {
  CHECK(schemacpp::schema_v<Order> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("shipping":{"additionalProperties":false,"description":"A postal address",)"
        R"("properties":{"city":{"type":"string"}},"required":["city"],)"
        R"("title":"Postal address","type":"object"},)"
        R"("billing":{"additionalProperties":false,)"
        R"("description":"Where to send the invoice",)"
        R"("properties":{"city":{"type":"string"}},"required":["city"],)"
        R"("title":"Postal address","type":"object"},)"
        R"("backup":{"anyOf":[)"
        R"({"additionalProperties":false,"description":"A postal address",)"
        R"("properties":{"city":{"type":"string"}},"required":["city"],)"
        R"("title":"Postal address","type":"object"},{"type":"null"}]},)"
        R"("unit":{"description":"Temperature unit","enum":["celsius","fahrenheit"],)"
        R"("title":"Unit","type":"string"},)"
        R"("display_unit":{"description":"Display unit",)"
        R"("enum":["celsius","fahrenheit"],"title":"Unit","type":"string"},)"
        R"("mode":{"deprecated":true,"enum":["basic","verbose"],"type":"string",)"
        R"("x-since":"0.1"}},)"
        R"("required":["shipping","billing","backup","unit","display_unit","mode"],)"
        R"("type":"object"})");
}

TEST_CASE("format and deprecated emit schema keywords and do not restrict decoding") {
  CHECK(schemacpp::schema_v<LegacyHeader> ==
        R"({"additionalProperties":false,"deprecated":true,"properties":{)"
        R"("sent_at":{"description":"Timestamp","format":"date-time","type":"string"},)"
        R"("token":{"anyOf":[{"deprecated":true,"type":"string"},{"type":"null"}]},)"
        R"("homepage":{"anyOf":[{"format":"uri","type":"string"},{"type":"null"}]}},)"
        R"("required":["sent_at","token","homepage"],"type":"object"})");

  // Schema-only: non-date text and deprecated fields still decode and encode.
  const auto decoded = schemacpp::decode<LegacyHeader>(
      R"({"homepage":"not a uri","sent_at":"yesterday","token":"abc"})");
  REQUIRE(decoded);
  CHECK(decoded->sent_at == "yesterday");
  CHECK(decoded->token == "abc");
  REQUIRE(decoded->homepage);
  CHECK(**decoded->homepage == "not a uri");
}

TEST_CASE("format and deprecated work on tool parameters") {
  const auto tools = schemacpp::bind<^^format_tools>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("when":{"format":"date-time","type":"string"},)"
        R"("channel":{"anyOf":[{"deprecated":true,"type":"string"},{"type":"null"}]}},)"
        R"("required":["when"],"type":"object"})");

  const auto reply = tools[0].invoke(R"({"when":"2026-11-28T15:00:00Z"})");
  REQUIRE(reply);
  CHECK(reply->text == R"("2026-11-28T15:00:00Z")");
}

namespace unqualified_annotations {

using namespace schemacpp::annotations;

struct[[ = skip_null, = rename_all{camel_case} ]] Profile {
  [[ = description{"Display name"}, = length{.min = 1} ]] std::string user_name;
  [[= range{.min = 1, .max = 120}]] std::int32_t max_age{30};
  std::optional<std::string> bio{};
};

struct[[= tool{"misplaced"}]] MisplacedToolAnnotation {
  std::int32_t value{};
};

} // namespace unqualified_annotations

TEST_CASE("using namespace schemacpp::annotations brings only annotations into scope") {
  using unqualified_annotations::Profile;

  CHECK(schemacpp::schema_v<Profile> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("userName":{"description":"Display name","minLength":1,"type":"string"},)"
        R"("maxAge":{"default":30,"maximum":120,"minimum":1,"type":"integer"},)"
        R"("bio":{"anyOf":[{"type":"string"},{"type":"null"}]}},)"
        R"("required":["userName"],"type":"object"})");

  const auto encoded = schemacpp::encode(Profile{.user_name = "Ada"});
  REQUIRE(encoded);
  CHECK(encoded->text == R"({"maxAge":30,"userName":"Ada"})");
}

} // namespace

static_assert(mentions(schemacpp::supported_value_diagnostic<
                           unqualified_annotations::MisplacedToolAnnotation>(),
                       "carries schemacpp::tool"));

static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleDescribedMember>(),
                       "a reflected member may have at most one "
                       "schemacpp::description annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleDescribedClass>(),
                       "has more than one schemacpp::description annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleDescribedEnum>(),
                       "has more than one schemacpp::description annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleFormat>(),
                       "has more than one keyword annotation with the key \"format\""));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<DoubleDeprecated>(),
             "has more than one keyword annotation with the key \"deprecated\""));
