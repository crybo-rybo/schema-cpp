#include "mentions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_tostring.hpp>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <inplace_vector>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <random>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {

// ---- Tagged variants ---------------------------------------------------------

struct[[= schemacpp::tag{"circle"}]] Circle {
  double radius{};
};

// "height" sorts before the "type" tag key and "width" after it, so the tag lands
// between them.
struct[[= schemacpp::tag{"rectangle"}]] Rectangle {
  double height{};
  double width{};
};

using Shape = std::variant<Circle, Rectangle>;

struct Drawing {
  [[= schemacpp::description{"Shapes to draw"}]] std::vector<Shape> shapes;
  std::optional<Shape> highlight = std::nullopt;
};

// Alternatives with no members, and one whose only key sorts after the tag.
struct[[= schemacpp::tag{"empty"}]] EmptyAlternative {};

struct[[= schemacpp::tag{"late"}]] LateAlternative {
  int zulu{};
};

using Edge = std::variant<EmptyAlternative, LateAlternative>;

// ---- Keys and null policy ----------------------------------------------------

struct Renamed {
  [[= schemacpp::name{"max_tokens"}]] std::uint32_t limit{};
  // One bracket may hold several annotations, each introduced by its own `=`.
  [[
    = schemacpp::name{"a_first"}, = schemacpp::description{"Sorted by its key"}
  ]] std::string zed;
};

struct[[= schemacpp::skip_null]] Sparse {
  std::optional<int> absent;
  [[= schemacpp::emit_null]] std::optional<int> explicit_null;
  std::optional<int> initialized = 3;
  int plain{};
};

struct MemberSkip {
  [[= schemacpp::skip_null]] std::optional<std::string> note;
  std::optional<std::string> other;
};

// ---- Lenient decoding --------------------------------------------------------

struct[[= schemacpp::ignore_unknown]] LenientInner {
  int kept{};
};

struct[[= schemacpp::ignore_unknown]] LenientEvent {
  LenientInner inner;
  std::string kind;
};

struct StrictHolder {
  LenientInner inner;
};

struct[[= schemacpp::tag{"delta"}]][[= schemacpp::ignore_unknown]] LenientDelta {
  std::string text;
};

struct[[= schemacpp::tag{"stop"}]] StrictStop {};

using StreamEvent = std::variant<LenientDelta, StrictStop>;

// ---- Encode-only and document-like shapes ------------------------------------

struct BorrowedTool {
  std::string_view description{};
  schemacpp::Json input_schema{};
  std::string_view name{};
};

struct[[= schemacpp::skip_null]] BorrowedRequest {
  std::optional<std::uint32_t> max_tokens{};
  std::string_view model{};
  bool stream{true};
  std::optional<std::string_view> system{};
  double temperature{};
  std::optional<std::vector<BorrowedTool>> tools{};
  std::optional<double> top_p{};
};

enum class Role {
  user,
  assistant,
};

struct[[= schemacpp::tag{"text"}]] DocText {
  std::string text;
};

struct[[= schemacpp::tag{"tool_call"}]] DocToolCall {
  schemacpp::Json arguments;
  std::string id;
  std::string name;
};

struct[[= schemacpp::tag{"tool_result"}]] DocToolResult {
  bool is_error{};
  schemacpp::Json result;
  std::string tool_call_id;
};

using DocBlock = std::variant<DocText, DocToolCall, DocToolResult>;

struct DocMessage {
  std::vector<DocBlock> content;
  Role role{};
};

struct Document {
  std::vector<DocMessage> messages;
  std::string system_prompt;
  std::uint64_t version{};
};

// ---- Families ----------------------------------------------------------------

struct ConstView {
  const int value;
};

struct Payload {
  schemacpp::Json body;
};

// Rejected shapes, checked through the diagnostics the entry points print.
struct Unannotated {
  int value{};
};

struct[[= schemacpp::tag{"left"}]] Left {
  int value{};
};

struct[[= schemacpp::tag{"left"}]] AlsoLeft {
  int other{};
};

struct[[= schemacpp::tag{"typed"}]] TypedAlternative {
  [[= schemacpp::name{"type"}]] std::string kind;
};

struct Colliding {
  [[= schemacpp::name{"key"}]] int first{};
  [[= schemacpp::name{"key"}]] int second{};
};

struct MisplacedSkip {
  [[= schemacpp::skip_null]] int value{};
};

struct HoldsView {
  std::string_view text;
};

struct Nested {
  std::vector<std::optional<wchar_t>> letters;
};

struct Outer {
  Nested nested;
};

// std::uint8_t is unsigned char, a character type, so the diagnostics that
// suggest a replacement must not suggest it.
struct Bytes {
  std::vector<std::uint8_t> data;
};

struct Flags {
  std::vector<bool> flags;
};

struct FlagsFixed {
  std::array<bool, 4> flags{};
};

struct Words {
  std::vector<std::uint16_t> words;
};

struct[[= schemacpp::tag{"bad"}]] BadAlternative {
  char letter{};
};

struct HoldsBad {
  std::vector<std::variant<BadAlternative>> items;
};

struct Base {
  int id{};
};

struct Derived : Base {
  [[= schemacpp::range{.min = 0}]] int count{};
};

enum UnscopedEnum {
  unscoped_first,
  unscoped_second,
};

struct Palette {
  int value{};
};

template <typename Type>
[[nodiscard]] schemacpp::Result<Type> decode_text(const std::string_view text) {
  return schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}});
}

} // namespace

// ---- Family membership -------------------------------------------------------

static_assert(schemacpp::SupportedValue<Shape>);
static_assert(schemacpp::SupportedValue<Drawing>);
static_assert(schemacpp::ToolArguments<Drawing>);
static_assert(schemacpp::SupportedValue<Edge>);
static_assert(schemacpp::SupportedValue<Renamed>);
static_assert(schemacpp::SupportedValue<Sparse>);
static_assert(schemacpp::SupportedValue<StreamEvent>);
static_assert(!schemacpp::ToolArguments<Shape>);

static_assert(schemacpp::Encodable<BorrowedRequest>);
static_assert(!schemacpp::Decodable<BorrowedRequest>);
static_assert(!schemacpp::SupportedValue<BorrowedRequest>);

static_assert(schemacpp::Encodable<Document>);
static_assert(schemacpp::Decodable<Document>);
static_assert(schemacpp::SupportedValue<Document>);
static_assert(schemacpp::ToolArguments<Document>);

static_assert(schemacpp::Encodable<ConstView>);
static_assert(!schemacpp::Decodable<ConstView>);
static_assert(schemacpp::Decodable<Payload>);
static_assert(schemacpp::Encodable<schemacpp::Json>);
static_assert(schemacpp::Decodable<std::optional<schemacpp::Json>>);
static_assert(schemacpp::SupportedValue<schemacpp::Json>);
static_assert(schemacpp::Encodable<std::string_view>);
static_assert(!schemacpp::Decodable<std::string_view>);

// decode<T>() produces a value, so its target is a cv-unqualified object type, and
// the concept agrees with the entry point's check.
static_assert(!schemacpp::Decodable<const Payload>);
static_assert(!schemacpp::Decodable<volatile Payload>);
static_assert(!schemacpp::Decodable<Payload&>);
static_assert(!schemacpp::Decodable<const Payload&>);
static_assert(!schemacpp::Decodable<Payload&&>);

namespace constrained {

// A wrapper constrained on the concept, as the concepts' documentation suggests,
// never reaches decode<T>() with a target decode<T>() rejects.
template <typename Type>
  requires schemacpp::Decodable<Type>
schemacpp::Result<Type> decode_checked(const schemacpp::Json& json) {
  return schemacpp::decode<Type>(json);
}

template <typename Type>
concept checked_decodable =
    requires(const schemacpp::Json& json) { decode_checked<Type>(json); };

static_assert(checked_decodable<Payload>);
static_assert(!checked_decodable<const Payload>);
static_assert(!checked_decodable<Payload&>);

} // namespace constrained

static_assert(!schemacpp::SupportedValue<std::variant<Unannotated, Left>>);
static_assert(!schemacpp::SupportedValue<std::variant<Left, int*>>);
static_assert(!schemacpp::SupportedValue<std::variant<Left, AlsoLeft>>);
static_assert(!schemacpp::SupportedValue<std::variant<TypedAlternative>>);
static_assert(!schemacpp::SupportedValue<Colliding>);
static_assert(!schemacpp::SupportedValue<MisplacedSkip>);
// A tagged class outside a variant, and a type key outside one, are ordinary.
static_assert(schemacpp::SupportedValue<Left>);
static_assert(schemacpp::SupportedValue<TypedAlternative>);

// ---- Diagnostics -------------------------------------------------------------

static_assert(mentions(schemacpp::supported_value_diagnostic<Outer>(),
                       "does not satisfy schemacpp::SupportedValue: "));
static_assert(mentions(schemacpp::supported_value_diagnostic<Outer>(),
                       "Outer::nested.letters[]: wchar_t is a character type"));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsBad>(),
                       "HoldsBad::items[]<"));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsBad>(),
                       "BadAlternative>.letter: char is a character type"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<Unannotated, Left>>(),
             "without a schemacpp::tag annotation"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<Left, int*>>(),
             "int* is not a supported reflected value"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<Left, AlsoLeft>>(),
             "that share the tag \"left\""));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<TypedAlternative>>(),
             "TypedAlternative::kind: has the JSON key \"type\""));
static_assert(mentions(schemacpp::supported_value_diagnostic<Colliding>(),
                       "has members first and second that both map to the JSON key "
                       "\"key\""));
static_assert(mentions(schemacpp::supported_value_diagnostic<MisplacedSkip>(),
                       "MisplacedSkip::value: is not a std::optional"));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsView>(),
                       "HoldsView::text: "));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsView>(),
                       " is encode-only borrowed text; decoding and schemas take "
                       "std::string"));
static_assert(mentions(schemacpp::decodable_diagnostic<ConstView>(),
                       "ConstView::value: is a const member"));
static_assert(schemacpp::supported_value_diagnostic<Document>().empty());
static_assert(mentions(schemacpp::tool_arguments_diagnostic<Shape>(),
                       "is not a plain aggregate; tool arguments decode from one "
                       "JSON object"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Bytes>(),
                       "Bytes::data[]: unsigned char is a character type, as "
                       "std::int8_t and std::uint8_t are; use std::int16_t or "
                       "std::uint16_t for a number"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Flags>(),
                       "Flags::flags: std::vector<bool> has no addressable elements"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Flags>(),
                       "std::inplace_vector<bool, N>"));
// Each replacement the diagnostics suggest is itself supported.
static_assert(schemacpp::SupportedValue<Words>);
static_assert(schemacpp::SupportedValue<FlagsFixed>);
static_assert(schemacpp::SupportedValue<std::inplace_vector<bool, 4>>);
static_assert(schemacpp::supported_value_diagnostic<Drawing>().empty());
// Each family's diagnostic agrees with its concept, and an entry point's
// diagnostic is the one the concept's diagnostic gives.
static_assert(schemacpp::encodable_diagnostic<BorrowedRequest>().empty());
static_assert(mentions(schemacpp::encodable_diagnostic<Bytes>(),
                       "does not satisfy schemacpp::Encodable: "));
static_assert(schemacpp::decodable_diagnostic<Payload>().empty());
static_assert(mentions(schemacpp::decodable_diagnostic<const Payload>(),
                       "is cv-qualified or a reference"));
static_assert(schemacpp::tool_arguments_diagnostic<Drawing>().empty());
static_assert(schemacpp::encodable_diagnostic<Bytes>() ==
              schemacpp::detail::encodable_diagnostic<Bytes>());
static_assert(mentions(schemacpp::encodable_diagnostic<Derived>(),
                       "Derived has a base class"));
static_assert(mentions(schemacpp::encodable_diagnostic<UnscopedEnum>(),
                       "is an unscoped enum; reflected enums are enum class"));
static_assert(mentions(schemacpp::detail::enumerators_diagnostic<UnscopedEnum>(),
                       "is an unscoped enum; reflected enums are enum class"));
static_assert(mentions(schemacpp::detail::enumerators_diagnostic<Palette>(),
                       "is not an enum, so it has no enumerator names"));
static_assert(
    mentions(schemacpp::detail::tags_diagnostic<std::variant<int, Circle>>(),
             "which carries no tag, so it does not have a tag for every alternative"));
static_assert(mentions(schemacpp::detail::tags_diagnostic<Circle>(),
                       "is not a std::variant, so it has no tags"));

// ---- Wire names --------------------------------------------------------------

namespace {

template <typename Type>
constexpr bool keys_are(const std::vector<std::string_view>& expected) {
  const auto& keys = schemacpp::keys_v<Type>;
  return std::vector<std::string_view>{keys.begin(), keys.end()} == expected;
}

template <typename Variant>
constexpr bool tags_are(const std::vector<std::string_view>& expected) {
  const auto& tags = schemacpp::tags_v<Variant>;
  return std::vector<std::string_view>{tags.begin(), tags.end()} == expected;
}

} // namespace

// Keys are the final JSON keys in encoding order, optional members included.
static_assert(keys_are<Renamed>({"a_first", "max_tokens"}));
static_assert(keys_are<Drawing>({"highlight", "shapes"}));
static_assert(keys_are<Sparse>({"absent", "explicit_null", "initialized", "plain"}));
// An alternative's tag member is not one of its keys.
static_assert(keys_are<Rectangle>({"height", "width"}));
static_assert(schemacpp::keys_v<EmptyAlternative>.empty());
// Encode-only aggregates have keys too, and the type may be qualified.
static_assert(keys_are<BorrowedRequest>({"max_tokens", "model", "stream", "system",
                                         "temperature", "tools", "top_p"}));
static_assert(keys_are<const Renamed&>({"a_first", "max_tokens"}));

// Tags follow the alternatives.
static_assert(tags_are<Shape>({"circle", "rectangle"}));
static_assert(tags_are<Edge>({"empty", "late"}));
static_assert(tags_are<StreamEvent>({"delta", "stop"}));

// ---- Schemas -----------------------------------------------------------------

static_assert(
    schemacpp::schema_v<Shape> ==
    R"({"anyOf":[{"additionalProperties":false,"properties":{"radius":{"default":0,"type":"number"},"type":{"enum":["circle"],"type":"string"}},"required":["type"],"type":"object"},{"additionalProperties":false,"properties":{"height":{"default":0,"type":"number"},"type":{"enum":["rectangle"],"type":"string"},"width":{"default":0,"type":"number"}},"required":["type"],"type":"object"}]})");

// An optional variant joins null to the alternatives; a described variant keeps
// its description beside anyOf.
static_assert(
    schemacpp::input_schema_v<Drawing> ==
    R"({"additionalProperties":false,"properties":{"highlight":{"anyOf":[{"additionalProperties":false,"properties":{"radius":{"default":0,"type":"number"},"type":{"enum":["circle"],"type":"string"}},"required":["type"],"type":"object"},{"additionalProperties":false,"properties":{"height":{"default":0,"type":"number"},"type":{"enum":["rectangle"],"type":"string"},"width":{"default":0,"type":"number"}},"required":["type"],"type":"object"},{"type":"null"}],"default":null},"shapes":{"description":"Shapes to draw","items":{"anyOf":[{"additionalProperties":false,"properties":{"radius":{"default":0,"type":"number"},"type":{"enum":["circle"],"type":"string"}},"required":["type"],"type":"object"},{"additionalProperties":false,"properties":{"height":{"default":0,"type":"number"},"type":{"enum":["rectangle"],"type":"string"},"width":{"default":0,"type":"number"}},"required":["type"],"type":"object"}]},"type":"array"}},"required":["shapes"],"type":"object"})");

static_assert(
    schemacpp::schema_v<Edge> ==
    R"({"anyOf":[{"additionalProperties":false,"properties":{"type":{"enum":["empty"],"type":"string"}},"required":["type"],"type":"object"},{"additionalProperties":false,"properties":{"type":{"enum":["late"],"type":"string"},"zulu":{"default":0,"type":"integer"}},"required":["type"],"type":"object"}]})");

static_assert(
    schemacpp::schema_v<Renamed> ==
    R"({"additionalProperties":false,"properties":{"a_first":{"description":"Sorted by its key","type":"string"},"max_tokens":{"default":0,"minimum":0,"type":"integer"}},"required":["a_first"],"type":"object"})");

// A skip_null member may be absent, so only the emit_null one stays required.
static_assert(
    schemacpp::schema_v<Sparse> ==
    R"({"additionalProperties":false,"properties":{"absent":{"anyOf":[{"type":"integer"},{"type":"null"}]},"explicit_null":{"anyOf":[{"type":"integer"},{"type":"null"}]},"initialized":{"anyOf":[{"type":"integer"},{"type":"null"}]},"plain":{"default":0,"type":"integer"}},"required":["explicit_null"],"type":"object"})");

// Lenient decoding does not open the schema: it describes what a producer sends.
static_assert(
    schemacpp::schema_v<LenientInner> ==
    R"({"additionalProperties":false,"properties":{"kept":{"default":0,"type":"integer"}},"required":[],"type":"object"})");

// Signed integers omit machine-width bounds; unsigned integers emit only
// "minimum":0 (omitting their type's maximum).
static_assert(schemacpp::schema_v<short> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<int> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<long> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<long long> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<std::int16_t> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<std::int32_t> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<std::int64_t> == R"({"type":"integer"})");
static_assert(schemacpp::schema_v<unsigned short> ==
              R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<unsigned> == R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<unsigned long> ==
              R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<unsigned long long> ==
              R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<std::uint16_t> ==
              R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<std::uint32_t> ==
              R"({"minimum":0,"type":"integer"})");
static_assert(schemacpp::schema_v<std::uint64_t> ==
              R"({"minimum":0,"type":"integer"})");

// ---- Runtime -----------------------------------------------------------------

TEST_CASE("tagged variants encode the tag at its canonical position") {
  const Drawing drawing{
      .shapes = {Circle{.radius = 1.5}, Rectangle{.height = 2, .width = 3}},
      .highlight = Shape{Rectangle{.height = 4, .width = 5}},
  };
  const auto expected = std::string{
      R"({"highlight":{"height":4,"type":"rectangle","width":5},)"
      R"("shapes":[{"radius":1.5,"type":"circle"},{"height":2,"type":"rectangle","width":3}]})"};

  const auto direct = schemacpp::encode_verbatim(drawing);
  REQUIRE(direct);
  CHECK(direct->text == expected);
  const auto canonical = schemacpp::encode(drawing);
  REQUIRE(canonical);
  CHECK(canonical->text == expected);

  CHECK(schemacpp::encode(Edge{EmptyAlternative{}})->text == R"({"type":"empty"})");
  CHECK(schemacpp::encode(Edge{LateAlternative{.zulu = 1}})->text ==
        R"({"type":"late","zulu":1})");
}

TEST_CASE("tagged variants decode by tag and round trip") {
  const auto text =
      std::string{R"({"highlight":null,"shapes":[{"radius":1.5,"type":"circle"},)"
                  R"({"height":2,"type":"rectangle","width":3}]})"};
  const auto decoded = decode_text<Drawing>(text);
  REQUIRE(decoded);
  REQUIRE(decoded->shapes.size() == 2);
  REQUIRE(std::holds_alternative<Circle>(decoded->shapes[0]));
  CHECK(std::get<Circle>(decoded->shapes[0]).radius == 1.5);
  REQUIRE(std::holds_alternative<Rectangle>(decoded->shapes[1]));
  CHECK(std::get<Rectangle>(decoded->shapes[1]).width == 3.0);
  CHECK_FALSE(decoded->highlight.has_value());
  CHECK(schemacpp::encode(*decoded)->text == text);

  const auto empty = decode_text<Edge>(R"({"type":"empty"})");
  REQUIRE(empty);
  CHECK(std::holds_alternative<EmptyAlternative>(*empty));
}

TEST_CASE("tagged variant decode failures list the declared tags") {
  const auto failure = [](const std::string_view text) {
    const auto decoded = decode_text<Drawing>(text);
    REQUIRE_FALSE(decoded);
    CHECK(decoded.error().message == decoded.error().model_message);
    return decoded.error().model_message;
  };

  CHECK(failure(R"({"shapes":[{"radius":1}]})") ==
        "$.shapes[0].type is a required member; must be one of: circle, rectangle");
  CHECK(failure(R"({"shapes":[{"type":"hexagon"}]})") ==
        "$.shapes[0].type must be one of: circle, rectangle");
  CHECK(failure(R"({"shapes":[{"type":7}]})") ==
        "$.shapes[0].type must be one of: circle, rectangle");
  CHECK(failure(R"({"shapes":[3]})") == "$.shapes[0] must be an object");
  CHECK(failure(R"({"shapes":[{"radius":"big","type":"circle"}]})") ==
        "$.shapes[0].radius must be a number");
  CHECK(failure(R"({"shapes":[{"radius":1,"side":2,"type":"circle"}]})") ==
        R"($.shapes[0] contains unknown member "side")");
  CHECK(failure(R"({"highlight":{"type":"square"},"shapes":[]})") ==
        "$.highlight.type must be one of: circle, rectangle");
}

TEST_CASE("a tagged class outside a variant neither writes nor accepts its tag") {
  CHECK(schemacpp::encode(Left{.value = 1})->text == R"({"value":1})");
  const auto decoded = decode_text<Left>(R"({"type":"left","value":1})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().model_message == R"($ contains unknown member "type")");
}

TEST_CASE("name annotations replace keys in encoding decoding and errors") {
  const Renamed value{.limit = 5, .zed = "z"};
  CHECK(schemacpp::encode(value)->text == R"({"a_first":"z","max_tokens":5})");

  const auto decoded = decode_text<Renamed>(R"({"a_first":"y","max_tokens":7})");
  REQUIRE(decoded);
  CHECK(decoded->limit == 7U);
  CHECK(decoded->zed == "y");

  auto rejected = decode_text<Renamed>(R"({"a_first":"y","limit":7})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == R"($ contains unknown member "limit")");

  rejected = decode_text<Renamed>(R"({"a_first":"y","max_tokens":-1})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$.max_tokens must be at least 0");

  rejected = decode_text<Renamed>(R"({"max_tokens":1})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == "$.a_first is a required member");

  // With several bad members, each is reported, in declaration order, even
  // though the first one's key sorts later.
  rejected = decode_text<Renamed>(R"({"a_first":1,"max_tokens":"x"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message ==
        "$.max_tokens must be an integer\n$.a_first must be a string");
}

TEST_CASE("keys_v lists what encode() writes and what a document must hold") {
  const auto encoded = schemacpp::encode(Renamed{.limit = 1, .zed = "z"});
  REQUIRE(encoded);
  const auto view = schemacpp::JsonView::parse(*encoded);
  REQUIRE(view);
  REQUIRE(view->size() == schemacpp::keys_v<Renamed>.size());
  for (std::size_t index = 0; index < schemacpp::keys_v<Renamed>.size(); ++index) {
    CHECK(view->key_at(index) == schemacpp::keys_v<Renamed>[index]);
  }

  // A member with an initializer is optional to decode; keys_v still lists it,
  // so a caller can require it.
  const auto partial =
      schemacpp::JsonView::parse(schemacpp::Json{.text = R"({"a_first":"v"})"});
  REQUIRE(partial);
  REQUIRE(schemacpp::decode<Renamed>(*partial));
  std::vector<std::string_view> missing{};
  for (const std::string_view key : schemacpp::keys_v<Renamed>) {
    if (!partial->find(key)) {
      missing.push_back(key);
    }
  }
  CHECK(missing == std::vector<std::string_view>{"max_tokens"});
}

TEST_CASE("tags_v matches a tag received apart from its object") {
  const auto is_shape = [](const std::string_view tag) {
    for (const std::string_view known : schemacpp::tags_v<Shape>) {
      if (known == tag) {
        return true;
      }
    }
    return false;
  };
  CHECK(is_shape("circle"));
  CHECK(is_shape("rectangle"));
  CHECK_FALSE(is_shape("triangle"));
}

TEST_CASE("skip_null omits disengaged members and reads their absence as null") {
  CHECK(schemacpp::encode(Sparse{.absent = std::nullopt,
                                 .explicit_null = std::nullopt,
                                 .initialized = std::nullopt})
            ->text == R"({"explicit_null":null,"plain":0})");
  CHECK(schemacpp::encode(Sparse{.absent = 1, .explicit_null = 2, .initialized = 3})
            ->text == R"({"absent":1,"explicit_null":2,"initialized":3,"plain":0})");

  // Absence overrides the initializer, so an encoded value decodes to itself.
  const auto decoded = decode_text<Sparse>(R"({"explicit_null":null})");
  REQUIRE(decoded);
  CHECK_FALSE(decoded->absent.has_value());
  CHECK_FALSE(decoded->explicit_null.has_value());
  CHECK_FALSE(decoded->initialized.has_value());
  CHECK(decoded->plain == 0);

  // An explicit null is still accepted where the member may be omitted.
  const auto explicit_null =
      decode_text<Sparse>(R"({"absent":null,"explicit_null":1})");
  REQUIRE(explicit_null);
  CHECK_FALSE(explicit_null->absent.has_value());
  CHECK(explicit_null->explicit_null == 1);

  const auto missing = decode_text<Sparse>("{}");
  REQUIRE_FALSE(missing);
  CHECK(missing.error().model_message == "$.explicit_null is a required member");

  CHECK(schemacpp::encode(MemberSkip{.note = std::nullopt, .other = std::nullopt})
            ->text == R"({"other":null})");
  CHECK(schemacpp::encode(MemberSkip{.note = "n", .other = std::nullopt})->text ==
        R"({"note":"n","other":null})");
  const auto member = decode_text<MemberSkip>(R"({"other":"o"})");
  REQUIRE(member);
  CHECK_FALSE(member->note.has_value());
  CHECK(member->other == "o");
}

TEST_CASE("ignore_unknown decodes leniently at its own level only") {
  const auto lenient = decode_text<LenientEvent>(
      R"({"inner":{"extra":1,"kept":2},"kind":"k","other":[1,2]})");
  REQUIRE(lenient);
  CHECK(lenient->inner.kept == 2);
  CHECK(lenient->kind == "k");

  // Unknown members are ignored; the declared ones are as strict as ever.
  auto rejected = decode_text<LenientEvent>(R"({"inner":{"kept":"two"},"kind":"k"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == "$.inner.kept must be an integer");
  rejected = decode_text<LenientEvent>(R"({"inner":{}})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == "$.kind is a required member");

  // A strict class around a lenient one stays strict.
  CHECK(decode_text<StrictHolder>(R"({"inner":{"extra":1,"kept":2}})"));
  const auto strict = decode_text<StrictHolder>(R"({"inner":{"kept":2},"surprise":1})");
  REQUIRE_FALSE(strict);
  CHECK(strict.error().model_message == R"($ contains unknown member "surprise")");

  // Leniency is per alternative, and never swallows the tag.
  const auto delta =
      decode_text<StreamEvent>(R"({"index":0,"text":"hi","type":"delta"})");
  REQUIRE(delta);
  CHECK(std::get<LenientDelta>(*delta).text == "hi");
  const auto stop = decode_text<StreamEvent>(R"({"index":0,"type":"stop"})");
  REQUIRE_FALSE(stop);
  CHECK(stop.error().model_message == R"($ contains unknown member "index")");
}

TEST_CASE("encode-only values borrow text and splice JSON verbatim") {
  const std::string model = "model-name";
  const BorrowedRequest body{
      .max_tokens = 1024,
      .model = model,
      .temperature = 0.7,
      .tools = std::vector<BorrowedTool>{{
          .description = "Tab\there",
          .input_schema = {.text = R"({"type":"object", "properties":{}})"},
          .name = "lookup",
      }},
  };

  const auto direct = schemacpp::encode_verbatim(body);
  REQUIRE(direct);
  CHECK(direct->text ==
        R"({"max_tokens":1024,"model":"model-name","stream":true,"temperature":0.7,)"
        R"("tools":[{"description":"Tab\there","input_schema":{"type":"object", )"
        R"("properties":{}},"name":"lookup"}]})");

  const auto canonical = schemacpp::encode(body);
  REQUIRE(canonical);
  CHECK(canonical->text ==
        R"({"max_tokens":1024,"model":"model-name","stream":true,"temperature":0.7,)"
        R"("tools":[{"description":"Tab\there","input_schema":{"properties":{},)"
        R"("type":"object"},"name":"lookup"}]})");

  CHECK(schemacpp::encode(BorrowedRequest{.model = "m", .system = "s", .top_p = 0.5})
            ->text ==
        R"({"model":"m","stream":true,"system":"s","temperature":0,"top_p":0.5})");
}

TEST_CASE("encode_verbatim() keeps payload text that encode() respells") {
  // Wider than any 64-bit integer, so canonical form reads it as a double.
  const Payload wide{.body = {.text = R"({"z": 12345678901234567890123, "a": 1.50})"}};
  const auto verbatim = schemacpp::encode_verbatim(wide);
  REQUIRE(verbatim);
  CHECK(verbatim->text == R"({"body":{"z": 12345678901234567890123, "a": 1.50}})");
  const auto canonical = schemacpp::encode(wide);
  REQUIRE(canonical);
  CHECK(canonical->text == R"({"body":{"a":1.5,"z":1.2345678901234568E22}})");

  // Numbers take std::to_chars' shortest text; keys and escapes stay canonical.
  CHECK(schemacpp::encode_verbatim(1e-7)->text == "1e-07");
  CHECK(schemacpp::encode(1e-7)->text == "1E-7");
  CHECK(schemacpp::encode_verbatim(Renamed{.limit = 3, .zed = "a\nb"})->text ==
        R"({"a_first":"a\nb","max_tokens":3})");
}

TEST_CASE("encode_verbatim() fails where encode() fails") {
  const auto non_finite =
      schemacpp::encode_verbatim(std::vector<double>{1.0, std::nan("")});
  REQUIRE_FALSE(non_finite);
  CHECK(non_finite.error().message == "$[1] must be finite");
  CHECK(non_finite.error().model_message.empty());

  const auto invalid = schemacpp::encode_verbatim(Payload{.body = {.text = "{"}});
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().message == "$.body is not valid JSON");

  const auto bad_text = schemacpp::encode_verbatim(DocText{.text = "bad \xff byte"});
  REQUIRE_FALSE(bad_text);
  CHECK(bad_text.error().message ==
        "the value holds a string that is not valid UTF-8, so it cannot be JSON");
}

// ---- Canonical spelling ------------------------------------------------------

namespace {

// encode() writes canonical text directly. It must write exactly the bytes that
// canonicalizing the verbatim writer's text writes, so the two spellings agree.
template <typename Type>
[[nodiscard]] std::optional<std::string> spelling_mismatch(const Type& value) {
  const auto direct = schemacpp::encode(value);
  const auto verbatim = schemacpp::encode_verbatim(value);
  if (!direct || !verbatim) {
    return direct ? "the verbatim writer failed" : "encode() failed";
  }
  const auto parsed = schemacpp::JsonView::parse(*verbatim);
  const auto canonical = parsed ? parsed->to_json().text : "nothing";
  if (canonical != direct->text) {
    return "verbatim " + verbatim->text + " canonicalizes to " + canonical +
           " but encode() wrote " + direct->text;
  }
  return std::nullopt;
}

template <typename Float>
[[nodiscard]] std::vector<std::string>
float_spelling_mismatches(const std::vector<Float>& values) {
  std::vector<std::string> mismatches{};
  for (const Float value : values) {
    if (const auto mismatch = spelling_mismatch(value)) {
      mismatches.push_back(*mismatch);
    }
  }
  return mismatches;
}

// Values at every boundary the spelling depends on: signed zeros, subnormals,
// every power of two and of ten, the edges of the positional range, and the
// integers around 2^53, 2^63, and 2^64, where the text of a whole double may or
// may not read back as an integer; then deterministic random bit patterns and
// random decimals.
template <typename Float> [[nodiscard]] std::vector<Float> spelling_cases() {
  using limits = std::numeric_limits<Float>;
  using Bits = std::conditional_t<sizeof(Float) == 8, std::uint64_t, std::uint32_t>;
  std::vector<Float> values{Float{0},      -Float{0},          limits::denorm_min(),
                            limits::min(), limits::max(),      limits::epsilon(),
                            Float{1},      Float{1} / Float{3}};
  for (const double value :
       {0.1, 123.456, 1e15, 1e16, 9.999999e15, 1e-4, 1e-5, 0.000123}) {
    values.push_back(static_cast<Float>(value));
  }
  for (int exponent = limits::min_exponent - limits::digits;
       exponent < limits::max_exponent; ++exponent) {
    values.push_back(std::ldexp(Float{1}, exponent));
  }
  for (int exponent = limits::min_exponent10 - limits::digits10;
       exponent <= limits::max_exponent10; ++exponent) {
    const auto text = "1e" + std::to_string(exponent);
    Float value{};
    if (std::from_chars(text.data(), text.data() + text.size(), value).ec ==
        std::errc{}) {
      values.push_back(value);
    }
  }
  for (const int exponent :
       {limits::digits - 1, limits::digits, limits::digits + 1, 62, 63, 64, 65}) {
    const auto whole = std::ldexp(Float{1}, exponent);
    for (int step = -4; step <= 4; ++step) {
      values.push_back(std::nextafter(whole, step < 0 ? Float{0} : limits::infinity()));
      values.push_back(whole + static_cast<Float>(step));
    }
  }
  values.push_back(static_cast<Float>(123456789012345680.0));
  values.push_back(static_cast<Float>(-9223372036854775808.0));
  values.push_back(static_cast<Float>(18446744073709551616.0));

  std::mt19937_64 generator{20261103};
  for (int sample = 0; sample < 20000; ++sample) {
    const auto value = std::bit_cast<Float>(static_cast<Bits>(generator()));
    if (std::isfinite(value)) {
      values.push_back(value);
    }
  }
  std::uniform_int_distribution<std::int64_t> mantissa{-99999999, 99999999};
  std::uniform_int_distribution<int> decimal_exponent{-30, 30};
  for (int sample = 0; sample < 20000; ++sample) {
    const auto text = std::to_string(mantissa(generator)) + "e" +
                      std::to_string(decimal_exponent(generator));
    Float value{};
    std::from_chars(text.data(), text.data() + text.size(), value);
    values.push_back(value);
  }
  for (const auto value : std::vector<Float>{values}) {
    values.push_back(-value);
  }
  return values;
}

} // namespace

TEST_CASE("encode() spells doubles as canonicalizing the verbatim text would") {
  const auto mismatches = float_spelling_mismatches(spelling_cases<double>());
  for (std::size_t index = 0; index < mismatches.size() && index < 5; ++index) {
    UNSCOPED_INFO(mismatches[index]);
  }
  CHECK(mismatches.empty());
}

TEST_CASE("encode() spells floats as canonicalizing the verbatim text would") {
  const auto mismatches = float_spelling_mismatches(spelling_cases<float>());
  for (std::size_t index = 0; index < mismatches.size() && index < 5; ++index) {
    UNSCOPED_INFO(mismatches[index]);
  }
  CHECK(mismatches.empty());
}

TEST_CASE("encode() canonicalizes spliced payloads as a whole-text pass would") {
  for (const std::string_view payload : {
           R"( { "b" : [ 1.0 , -0 , 1e2 , 2.50 ] , "a" : null , "b" : true } )",
           R"({"Aé😀":"\/\u001f\b\t"})",
           "18446744073709551615",
           "-9223372036854775808",
           "1E400",
           R"("text")",
       }) {
    INFO(payload);
    const Payload value{.body = {.text = std::string{payload}}};
    if (!schemacpp::is_valid_json(payload)) {
      CHECK_FALSE(schemacpp::encode(value));
      continue;
    }
    CHECK(spelling_mismatch(value) == std::nullopt);
  }
  CHECK(
      spelling_mismatch(BorrowedRequest{
          .max_tokens = 7,
          .model = "m\x7f\"\\\n",
          .temperature = 1e-7,
          .tools =
              std::vector<BorrowedTool>{{.input_schema = {.text = R"({"z":1,"a":2})"}}},
          .top_p = 0.1}) == std::nullopt);
}

TEST_CASE("strings are escaped as the canonical writer escapes them") {
  // Every byte JSON requires escaping, then DEL and multi-byte UTF-8, which pass
  // through: the codec's run-time writer and the core's agree byte for byte.
  const std::string text = "\"\\/\b\f\n\r\t\x01\x1f\x7f\xc3\xa9";
  const auto expected =
      std::string{R"("\"\\/\b\f\n\r\t\u0001\u001F)"} + "\x7f\xc3\xa9\"";
  CHECK(schemacpp::encode(text)->text == expected);
  CHECK(schemacpp::encode_verbatim(text)->text == expected);
  CHECK(schemacpp::escape_json_string(text) == expected);
  CHECK(decode_text<std::string>(expected).value() == text);
}

TEST_CASE("encode() rejects a string that is not UTF-8") {
  const auto encoded = schemacpp::encode(DocText{.text = "bad \xff byte"});
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message ==
        "the value holds a string that is not valid UTF-8, so it cannot be JSON");
  CHECK(encoded.error().model_message.empty());
}

TEST_CASE("encode() reports spliced payloads that nest too deep together") {
  // Each payload is valid alone; the enclosing object takes the whole text one
  // level past the parser's limit, and the text is ASCII throughout.
  const auto nest = [](const std::size_t depth) {
    return schemacpp::Json{.text =
                               std::string(depth, '[') + "0" + std::string(depth, ']')};
  };
  constexpr std::string_view reason =
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON";
  const DocToolResult deep{.result = nest(256), .tool_call_id = "c"};
  REQUIRE(schemacpp::JsonView::parse(deep.result));

  const auto encoded = schemacpp::encode(deep);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == reason);
  CHECK(encoded.error().model_message.empty());

  const auto verbatim = schemacpp::encode_verbatim(deep);
  REQUIRE_FALSE(verbatim);
  CHECK(verbatim.error().message == reason);

  CHECK(schemacpp::encode(DocToolResult{.result = nest(255), .tool_call_id = "c"}));
}

TEST_CASE("encode_verbatim() checks the depth of the text it writes") {
  // The earlier `x` sits at the parser's limit within the payload. encode() drops
  // it as a duplicate key; encode_verbatim() keeps it, one level deeper inside the
  // enclosing object.
  const schemacpp::Json payload{
      .text = R"({"x":)" + std::string(255, '[') + "0" + std::string(255, ']') +
              R"(,"x":0})",
  };
  REQUIRE(schemacpp::is_valid_json(payload.text));
  const DocToolResult value{.result = payload, .tool_call_id = "c"};

  const auto encoded = schemacpp::encode(value);
  REQUIRE(encoded);
  CHECK(encoded->text == R"({"is_error":false,"result":{"x":0},"tool_call_id":"c"})");

  const auto verbatim = schemacpp::encode_verbatim(value);
  REQUIRE_FALSE(verbatim);
  CHECK(verbatim.error().message ==
        "the value nests arrays and objects more than 256 deep, so it cannot be JSON");
}

// ---- The writer's text, held to the parser's rules ----------------------------
//
// Neither encoder reads its finished text back: each part is checked as it is
// written. These tests hold the text to what the parser accepts all the same.

namespace {

struct ByteKey {
  [[= schemacpp::name{"k\xff"}]] std::int32_t value{};
};

struct[[= schemacpp::tag{"t\xff"}]] ByteTag {
  std::int32_t value{};
};

static_assert(!schemacpp::SupportedValue<ByteKey> &&
              !schemacpp::SupportedValue<ByteTag>);

struct[[= schemacpp::tag{"plain"}]] PlainTag {
  std::string text{};
};

struct Texts {
  std::vector<std::string> list{};
  std::optional<std::string> maybe{};
  DocText nested{};
  std::string_view view{};
};

constexpr std::string_view not_utf8 =
    "the value holds a string that is not valid UTF-8, so it cannot be JSON";

// What both encoders make of `value`: "accepted" when both write text that the
// parser reads, or the failure both report.
template <typename Type> [[nodiscard]] std::string written(const Type& value) {
  const auto canonical = schemacpp::encode(value);
  const auto verbatim = schemacpp::encode_verbatim(value);
  REQUIRE(canonical.has_value() == verbatim.has_value());
  if (!canonical) {
    CHECK(canonical.error().model_message.empty());
    CHECK(canonical.error().issues.empty());
    CHECK(verbatim.error().message == canonical.error().message);
    return canonical.error().message;
  }
  CHECK(schemacpp::is_valid_json(canonical->text));
  CHECK(schemacpp::is_valid_json(verbatim->text));
  return "accepted";
}

} // namespace

TEST_CASE("a string that is not UTF-8 is refused wherever the value holds it") {
  const std::string good = "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80";
  const std::string bad = "caf\xc3";
  CHECK(written(good) == "accepted");
  CHECK(written(std::string_view{good}) == "accepted");
  CHECK(written(Texts{.list = {good, good},
                      .maybe = good,
                      .nested = {.text = good},
                      .view = good}) == "accepted");

  CHECK(written(bad) == not_utf8);
  CHECK(written(std::string_view{bad}) == not_utf8);
  CHECK(written(std::optional<std::string>{bad}) == not_utf8);
  CHECK(written(std::array<std::string, 2>{good, bad}) == not_utf8);
  CHECK(written(Texts{.list = {good, bad}}) == not_utf8);
  CHECK(written(Texts{.maybe = bad}) == not_utf8);
  CHECK(written(Texts{.nested = {.text = bad}}) == not_utf8);
  CHECK(written(Texts{.view = bad}) == not_utf8);
  CHECK(written(DocBlock{DocText{.text = bad}}) == not_utf8);

  // The forms UTF-8 forbids: an overlong form, an encoded surrogate, a code
  // point past U+10FFFF, a stray continuation byte, and a sequence cut short
  // before the end of the text and by it.
  for (const std::string_view text :
       {"\xc0\x80", "\xe0\x9f\xbf", "\xed\xa0\x80", "\xf4\x90\x80\x80",
        "\xf8\x88\x80\x80\x80", "\x80", "\xe2\x82 ", "\xf0\x9f\x98"}) {
    CAPTURE(text);
    CHECK(written(text) == not_utf8);
    CHECK(written("a long enough run of plain text " + std::string{text}) == not_utf8);
  }
  // The last code point before the surrogates, and the last of all.
  CHECK(written(std::string_view{"\xed\x9f\xbf\xf4\x8f\xbf\xbf"}) == "accepted");
}

TEST_CASE("is_valid_utf8 matches encode(std::string)") {
  constexpr std::array<std::string_view, 14> valid_samples{
      "",
      "plain ASCII",
      "\"quotes\" and \\backslashes\\",
      "\x01\t\n\r\x1F\x7F",
      std::string_view{"\0", 1},
      std::string_view{"a\0b", 3},
      "\xC2\x80",
      "\xDF\xBF",
      "\xE0\xA0\x80",
      "\xED\x9F\xBF",
      "\xEE\x80\x80",
      "\xEF\xBF\xBF",
      "\xF0\x90\x80\x80",
      "\xF4\x8F\xBF\xBF",
  };
  for (const std::string_view text : valid_samples) {
    CAPTURE(text);
    CHECK(schemacpp::is_valid_utf8(text));
    CHECK(schemacpp::encode(std::string{text}).has_value());
  }

  constexpr std::array<std::string_view, 21> invalid_samples{
      "\xC0\x80",
      "\xC1\xBF",
      "\xE0\x80\x80",
      "\xE0\x9F\xBF",
      "\xF0\x80\x80\x80",
      "\xF0\x8F\xBF\xBF",
      "\xC2",
      "\xE0\xA0",
      "\xE2\x82 ",
      "\xF0\x9F\x98",
      "\x80",
      "\xBF",
      "\xC0",
      "\xF5\x80\x80\x80",
      "\xF8\x88\x80\x80\x80",
      "\xFE",
      "\xFF",
      "\xED\xA0\x80",
      "\xED\xBF\xBF",
      "\xF4\x90\x80\x80",
      "\xF4\xBF\xBF\xBF",
  };
  for (const std::string_view text : invalid_samples) {
    CAPTURE(text);
    CHECK_FALSE(schemacpp::is_valid_utf8(text));
    const auto encoded = schemacpp::encode(std::string{text});
    REQUIRE_FALSE(encoded);
    CHECK(encoded.error().message == not_utf8);
  }
}

TEST_CASE("a key or a tag that is not UTF-8 is refused") {
  CHECK(written(ByteKey{.value = 1}) == not_utf8);
  CHECK(written(std::vector<ByteKey>{{.value = 1}}) == not_utf8);
  using Tagged = std::variant<PlainTag, ByteTag>;
  CHECK(written(Tagged{ByteTag{.value = 1}}) == not_utf8);
  // No object of the type is written, so nothing of it reaches the text.
  CHECK(written(std::vector<ByteKey>{}) == "accepted");
  CHECK(written(Tagged{PlainTag{.text = "fine"}}) == "accepted");
  // Outside a variant the tag is not written.
  CHECK(written(ByteTag{.value = 1}) == "accepted");
}

TEST_CASE("encoding reports the first failure in the order it writes") {
  // `body` is written before `text` would be, were there one; in a vector, the
  // elements are written in order.
  const schemacpp::Json invalid{.text = "{"};
  const std::string bad = "\xff";
  const auto payload_first = schemacpp::encode(std::vector<DocBlock>{
      DocToolResult{.result = invalid, .tool_call_id = "c"}, DocText{.text = bad}});
  REQUIRE_FALSE(payload_first);
  CHECK(payload_first.error().message == "$[0].result is not valid JSON");
  const auto text_first = schemacpp::encode(std::vector<DocBlock>{
      DocText{.text = bad}, DocToolResult{.result = invalid, .tool_call_id = "c"}});
  REQUIRE_FALSE(text_first);
  CHECK(text_first.error().message == not_utf8);
}

TEST_CASE("a payload that is not JSON is not valid, however deep it stands") {
  // A payload one level too deep for where it stands is reported as nesting,
  // but only when it is JSON: one that also breaks another rule further on, or
  // that nests too deep even alone, is not valid JSON.
  const auto nest = [](const std::size_t depth) {
    return std::string(depth, '[') + "0" + std::string(depth, ']');
  };
  constexpr std::string_view too_deep =
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON";
  const auto in_result = [](std::string text) {
    return DocToolResult{.result = {.text = std::move(text)}, .tool_call_id = "c"};
  };
  CHECK(written(in_result(nest(255))) == "accepted");
  CHECK(written(in_result(nest(256))) == too_deep);
  CHECK(written(in_result(nest(256) + "]")) == "$.result is not valid JSON");
  CHECK(written(in_result(nest(257))) == "$.result is not valid JSON");
  CHECK(written(schemacpp::Json{.text = nest(256)}) == "accepted");
  CHECK(written(schemacpp::Json{.text = nest(257)}) == "$ is not valid JSON");
}

TEST_CASE("encode() takes a reference or cv-qualified type argument") {
  // As a generic wrapper forwarding its own T writes it: the value type decides.
  std::optional<int> value{42};
  static_assert(schemacpp::Encodable<std::optional<int>&>);
  CHECK(schemacpp::encode<std::optional<int>&>(value)->text == "42");
  CHECK(schemacpp::encode<const std::optional<int>&>(value)->text == "42");
  CHECK(schemacpp::encode<const std::optional<int>>(value)->text == "42");
  const DocText text{.text = "hi"};
  CHECK(schemacpp::encode<const DocText&>(text)->text == R"({"text":"hi"})");
  CHECK(schemacpp::encode_verbatim<std::optional<int>&>(value)->text == "42");
}

TEST_CASE("an invalid spliced JSON payload fails encoding at its path") {
  for (const auto* text : {"", "   ", "{", R"({"a":1} 2)", "nul"}) {
    const BorrowedRequest body{
        .model = "m",
        .tools = std::vector<BorrowedTool>{{.input_schema = {.text = text}}},
    };
    const auto encoded = schemacpp::encode_verbatim(body);
    REQUIRE_FALSE(encoded);
    CHECK(encoded.error().message == "$.tools[0].input_schema is not valid JSON");
    CHECK(encoded.error().model_message.empty());
  }
}

TEST_CASE("document-like values round trip byte for byte") {
  const auto text = std::string{
      R"({"messages":[{"content":[{"text":"hello","type":"text"}],"role":"user"},)"
      R"({"content":[{"text":"calling","type":"text"},{"arguments":{"city":"Oslo",)"
      R"("days":[1,2]},"id":"call-1","name":"forecast","type":"tool_call"}],)"
      R"("role":"assistant"},{"content":[{"is_error":false,"result":{"summary":)"
      R"("sunny","temperature_c":21.5},"tool_call_id":"call-1","type":"tool_result"}],)"
      R"("role":"user"}],"system_prompt":"Be brief.","version":1})"};

  const auto decoded = decode_text<Document>(text);
  REQUIRE(decoded);
  REQUIRE(decoded->messages.size() == 3);
  CHECK(decoded->messages[1].role == Role::assistant);
  const auto& call = std::get<DocToolCall>(decoded->messages[1].content[1]);
  CHECK(call.arguments.text == R"({"city":"Oslo","days":[1,2]})");
  const auto& result = std::get<DocToolResult>(decoded->messages[2].content[0]);
  CHECK(result.result.text == R"({"summary":"sunny","temperature_c":21.5})");

  const auto direct = schemacpp::encode_verbatim(*decoded);
  REQUIRE(direct);
  CHECK(direct->text == text);
  const auto canonical = schemacpp::encode(*decoded);
  REQUIRE(canonical);
  CHECK(canonical->text == text);
}

TEST_CASE("decoding a JSON member captures the source text of any value") {
  constexpr std::string_view raw_body =
      R"({"b":[1, 2.50, 1e2, -0, 123456789012345678901234567890, 0.10000000000000000001],)"
      R"("s":"\u0041","dup":1,"dup":2,"a":null})";
  const auto decoded = decode_text<Payload>(std::string{R"({"body":  )"} +
                                            std::string{raw_body} + "  }");
  REQUIRE(decoded);
  CHECK(decoded->body.text == raw_body);

  // encode_verbatim() preserves the decoded payload byte for byte, while
  // encode() still canonicalizes it.
  const auto verbatim = schemacpp::encode_verbatim(*decoded);
  REQUIRE(verbatim);
  CHECK(verbatim->text == R"({"body":)" + std::string{raw_body} + "}");
  const auto canonical = schemacpp::encode(*decoded);
  REQUIRE(canonical);
  CHECK(
      canonical->text ==
      R"({"body":{"a":null,"b":[1,2.5,100,-0,1.2345678901234568E29,0.1],"dup":2,"s":"A"}})");

  CHECK(decode_text<Payload>(R"({"body":null})")->body.text == "null");
  CHECK_FALSE(decode_text<Payload>("{}"));
  CHECK(schemacpp::encode(ConstView{.value = 4})->text == R"({"value":4})");
  CHECK(decode_text<Payload>(R"({"body":"text"})")->body.text == R"("text")");
  CHECK(decode_text<schemacpp::Json>("  [ true , 1.50 ]  ")->text == "[ true , 1.50 ]");
  CHECK_FALSE(decode_text<std::optional<schemacpp::Json>>("null")->has_value());
  CHECK(decode_text<std::optional<schemacpp::Json>>("  { \"z\" : 1.00 , \"a\" : 2 }  ")
            ->value()
            .text == R"({ "z" : 1.00 , "a" : 2 })");
}

TEST_CASE("JsonView serializes the viewed node canonically") {
  const auto parsed = schemacpp::JsonView::parse(
      schemacpp::Json{.text = R"({"z":[1, 2],"a":{"d":null,"c":"x"}})"});
  REQUIRE(parsed);
  CHECK(parsed->to_json().text == R"({"a":{"c":"x","d":null},"z":[1,2]})");
  CHECK(parsed->find("a")->to_json().text == R"({"c":"x","d":null})");
  CHECK(parsed->find("z")->at(1)->to_json().text == "2");
  CHECK(schemacpp::JsonView{}.to_json().text == "null");
}

TEST_CASE("public decoding reports path-based messages") {
  auto decoded = decode_text<Renamed>("{");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().message ==
        "JSON text is not valid JSON: unexpected end of input at line 1, column 2");
  CHECK(decoded.error().model_message ==
        "JSON text is not valid JSON: unexpected end of input at line 1, column 2");

  decoded = decode_text<Renamed>("[]");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().message == "$ must be an object");
  CHECK(decoded.error().model_message == "$ must be an object");

  const auto view =
      schemacpp::JsonView::parse(schemacpp::Json{.text = R"({"a_first":"v"})"});
  REQUIRE(view);
  const auto from_view = schemacpp::decode<Renamed>(*view);
  REQUIRE(from_view);
  CHECK(from_view->zed == "v");
  CHECK(from_view->limit == 0U);

  CHECK(decode_text<std::vector<Role>>(R"(["user","assistant"])").value() ==
        std::vector<Role>{Role::user, Role::assistant});
  const auto role = decode_text<Role>(R"("system")");
  REQUIRE_FALSE(role);
  CHECK(role.error().model_message ==
        "$ is not a declared enumerator; must be one of: user, assistant");
}

TEST_CASE("decode() reads the value its view shows and owns what it returns") {
  // A child view decodes the value it shows, not the document's root.
  const auto document = schemacpp::JsonView::parse(
      R"({"items":[{"a_first":"first"},{"a_first":"second","max_tokens":7}]})");
  REQUIRE(document);
  const auto second = schemacpp::decode<Renamed>(*document->find("items")->at(1));
  REQUIRE(second);
  CHECK(second->zed == "second");
  CHECK(second->limit == 7U);
  const auto items = schemacpp::decode<std::vector<Renamed>>(*document->find("items"));
  REQUIRE(items);
  REQUIRE(items->size() == 2);
  CHECK(items->front().zed == "first");

  // The decoded value keeps nothing of the document: the only view of this one
  // is gone before the value is read. Both strings are too long for the
  // small-string buffer, so a borrowed one would read freed memory.
  const auto owned = schemacpp::decode<std::vector<std::string>>(
      *schemacpp::JsonView::parse(R"(["a string longer than the small buffer"])"));
  REQUIRE(owned);
  CHECK(owned->front() == "a string longer than the small buffer");
  const auto payload = schemacpp::decode<schemacpp::Json>(*schemacpp::JsonView::parse(
      R"( { "key" : "a string longer than the small buffer" } )"));
  REQUIRE(payload);
  CHECK(payload->text == R"({ "key" : "a string longer than the small buffer" })");

  // An empty view shows a null.
  const schemacpp::JsonView empty{};
  CHECK(schemacpp::decode<std::optional<std::int32_t>>(empty).value() == std::nullopt);
  CHECK(schemacpp::decode<schemacpp::Json>(empty).value().text == "null");
  const auto refused = schemacpp::decode<Renamed>(empty);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().message == "$ must be an object");
}

TEST_CASE("encoding reports a valueless variant instead of throwing") {
  struct ThrowingText {
    // NOLINTNEXTLINE(google-explicit-constructor): the conversion is the point.
    operator std::string() const { throw 1; }
  };
  DocBlock block{DocText{.text = "before"}};
  try {
    block.emplace<DocText>(ThrowingText{});
  } catch (const int) {
  }
  REQUIRE(block.valueless_by_exception());

  const auto encoded = schemacpp::encode(block);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == "$ is a variant left valueless by an exception");
}

// ---- Decode issues -----------------------------------------------------------

namespace {

struct Account {
  std::string name;
  std::int16_t age{};
  bool active{};
  Role role{};
};

struct Address {
  std::string city;
  std::uint32_t zip{};
};

struct Customer {
  Address home;
  std::optional<Address> work = std::nullopt;
  std::vector<std::int32_t> scores;
  std::array<bool, 2> flags{};
};

// Keys that a path cannot spell in dot shorthand.
struct Awkward {
  [[= schemacpp::name{"content-type"}]] std::string content_type;
  [[= schemacpp::name{"a.b"}]] std::vector<int> dotted;
  [[= schemacpp::name{"\"]"}]] bool quote{};
};

struct AwkwardNumber {
  [[= schemacpp::name{"a.b"}]] double value{};
};

struct Bulk {
  std::vector<int> values;
  std::string after;
};

// Declared out of key order, with a key that a name moves and one that may be
// absent, so the order of the fields is neither the keys' nor the document's.
// The members without an initializer are the required ones.
struct Scattered {
  int foxtrot;
  [[= schemacpp::name{"hotel"}]] int alpha;
  int delta = 4;
  int bravo;
};

using schemacpp::IssueKind;
using Issues = std::vector<schemacpp::Issue>;

constexpr std::string_view stopped_line =
    "further issues past the first 64 were not reported";

// A JSON array of `count` strings, each an issue where Bulk wants integers.
[[nodiscard]] std::string wrong_values(const std::size_t count) {
  std::string text{"["};
  for (std::size_t index = 0; index < count; ++index) {
    text.append(index == 0 ? R"("x")" : R"(,"x")");
  }
  text.push_back(']');
  return text;
}

// The message lines of the first `count` wrong values, joined.
[[nodiscard]] std::string wrong_value_lines(const std::size_t count) {
  std::string text{};
  for (std::size_t index = 0; index < count; ++index) {
    text.append(index == 0 ? "" : "\n")
        .append("$.values[" + std::to_string(index) + "] must be an integer");
  }
  return text;
}

} // namespace

// Issues print as `kind at path: reason`, so a failed comparison shows them.
template <> struct Catch::StringMaker<schemacpp::IssueKind> {
  static std::string convert(const schemacpp::IssueKind kind) {
    const std::string_view name = schemacpp::enumerator_name(kind);
    return std::string{name.empty() ? "an undeclared enumerator" : name};
  }
};

template <> struct Catch::StringMaker<schemacpp::Issue> {
  static std::string convert(const schemacpp::Issue& issue) {
    return StringMaker<schemacpp::IssueKind>::convert(issue.kind) + " at " +
           schemacpp::json_path(issue.path) + ": " + issue.reason;
  }
};

TEST_CASE("decoding reports every issue in an object, in declaration order") {
  const auto decoded = decode_text<Account>(
      R"({"active":"yes","age":70000,"extra":1,"name":7,"role":"admin"})");
  REQUIRE_FALSE(decoded);
  // Unknown members are found before the declared ones are read.
  CHECK(decoded.error().issues ==
        Issues{
            {.kind = IssueKind::unknown_member,
             .reason = R"(contains unknown member "extra")",
             .unknown_key = "extra"},
            {.kind = IssueKind::wrong_type,
             .path = {"name"},
             .reason = "must be a string"},
            {.kind = IssueKind::out_of_range,
             .path = {"age"},
             .reason = "must be at most 32767"},
            {.kind = IssueKind::wrong_type,
             .path = {"active"},
             .reason = "must be a boolean"},
            {.kind = IssueKind::unknown_enumerator,
             .path = {"role"},
             .reason = "is not a declared enumerator; must be one of: user, assistant"},
        });
  constexpr std::string_view message =
      "$ contains unknown member \"extra\"\n"
      "$.name must be a string\n"
      "$.age must be at most 32767\n"
      "$.active must be a boolean\n"
      "$.role is not a declared enumerator; must be one of: user, assistant";
  CHECK(decoded.error().message == message);
  CHECK(decoded.error().model_message == message);

  // Each unknown member is its own issue, in key order, and a missing required
  // member is one more.
  const auto sparse = decode_text<Account>(R"({"b":1,"a":2})");
  REQUIRE_FALSE(sparse);
  CHECK(sparse.error().issues == Issues{
                                     {.kind = IssueKind::unknown_member,
                                      .reason = R"(contains unknown member "a")",
                                      .unknown_key = "a"},
                                     {.kind = IssueKind::unknown_member,
                                      .reason = R"(contains unknown member "b")",
                                      .unknown_key = "b"},
                                     {.kind = IssueKind::missing_member,
                                      .path = {"name"},
                                      .reason = "is a required member"},
                                 });
  CHECK(sparse.error().model_message == "$ contains unknown member \"a\"\n"
                                        "$ contains unknown member \"b\"\n"
                                        "$.name is a required member");
}

TEST_CASE("an object's members reach their fields wherever other members fall") {
  // The decoder pairs members with fields in one pass over both in key order
  // (pair_members): every field gets its own value, in whatever order the
  // text has them.
  const auto decoded =
      decode_text<Scattered>(R"({"hotel":8,"foxtrot":6,"delta":40,"bravo":2})");
  REQUIRE(decoded);
  CHECK(decoded->foxtrot == 6);
  CHECK(decoded->alpha == 8);
  CHECK(decoded->delta == 40);
  CHECK(decoded->bravo == 2);

  // An absent member with a default keeps it, between two that are present.
  const auto defaulted = decode_text<Scattered>(R"({"bravo":2,"foxtrot":6,"hotel":8})");
  REQUIRE(defaulted);
  CHECK(defaulted->delta == 4);
  CHECK(defaulted->foxtrot == 6);

  // Undeclared members before, between, and after the declared ones, one of
  // them the identifier that a name replaced: each is reported in key order,
  // then the missing ones in declaration order, and the rest still decode.
  const auto crowded = decode_text<Scattered>(
      R"({"zulu":0,"golf":0,"echo":0,"charlie":0,"alpha":0,"delta":"x","bravo":2})");
  REQUIRE_FALSE(crowded);
  CHECK(crowded.error().model_message == "$ contains unknown member \"alpha\"\n"
                                         "$ contains unknown member \"charlie\"\n"
                                         "$ contains unknown member \"echo\"\n"
                                         "$ contains unknown member \"golf\"\n"
                                         "$ contains unknown member \"zulu\"\n"
                                         "$.foxtrot is a required member\n"
                                         "$.hotel is a required member\n"
                                         "$.delta must be an integer");

  // A key that only starts as a field's does, or that a field's starts, is
  // neither that field nor in its way.
  const auto prefixes = decode_text<Scattered>(
      R"({"brav":0,"bravo":2,"bravos":0,"foxtrot":6,"hotel":8,"hotels":0})");
  REQUIRE_FALSE(prefixes);
  CHECK(prefixes.error().model_message == "$ contains unknown member \"brav\"\n"
                                          "$ contains unknown member \"bravos\"\n"
                                          "$ contains unknown member \"hotels\"");

  // No members at all: every required field is missing, and nothing else.
  const auto empty = decode_text<Scattered>("{}");
  REQUIRE_FALSE(empty);
  CHECK(empty.error().model_message == "$.foxtrot is a required member\n"
                                       "$.hotel is a required member\n"
                                       "$.bravo is a required member");
}

TEST_CASE("a variant alternative's members pair around its tag") {
  // The tag sorts between "height" and "width", and is no unknown member; one
  // on either side of it is.
  const auto shape = decode_text<Shape>(R"({"width":3,"type":"rectangle","height":2})");
  REQUIRE(shape);
  CHECK(std::get<Rectangle>(*shape).height == 2.0);
  CHECK(std::get<Rectangle>(*shape).width == 3.0);

  const auto extra = decode_text<Shape>(
      R"({"area":6,"height":2,"type":"rectangle","unit":"m","width":3})");
  REQUIRE_FALSE(extra);
  CHECK(extra.error().model_message == "$ contains unknown member \"area\"\n"
                                       "$ contains unknown member \"unit\"");

  // An alternative with no fields takes its tag alone.
  CHECK(decode_text<Edge>(R"({"type":"empty"})"));
  const auto crowded = decode_text<Edge>(R"({"a":1,"type":"empty","z":2})");
  REQUIRE_FALSE(crowded);
  CHECK(crowded.error().model_message == "$ contains unknown member \"a\"\n"
                                         "$ contains unknown member \"z\"");
}

TEST_CASE("issues inside nested objects, optionals, and arrays carry full paths") {
  const auto decoded = decode_text<Customer>(
      R"({"flags":[true,1],"home":{"zip":-1},"scores":[1,"two",3,4.5],)"
      R"("work":{"city":null,"zip":"x"}})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues == Issues{
                                      {.kind = IssueKind::missing_member,
                                       .path = {"home", "city"},
                                       .reason = "is a required member"},
                                      {.kind = IssueKind::out_of_range,
                                       .path = {"home", "zip"},
                                       .reason = "must be at least 0"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"work", "city"},
                                       .reason = "must be a string"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"work", "zip"},
                                       .reason = "must be an integer"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"scores", 1UZ},
                                       .reason = "must be an integer"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"scores", 3UZ},
                                       .reason = "must be an integer"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"flags", 1UZ},
                                       .reason = "must be a boolean"},
                                  });
  constexpr std::string_view message = "$.home.city is a required member\n"
                                       "$.home.zip must be at least 0\n"
                                       "$.work.city must be a string\n"
                                       "$.work.zip must be an integer\n"
                                       "$.scores[1] must be an integer\n"
                                       "$.scores[3] must be an integer\n"
                                       "$.flags[1] must be a boolean";
  CHECK(decoded.error().message == message);
  CHECK(decoded.error().model_message == message);
}

TEST_CASE("a value of the wrong JSON type is one issue, and nothing inside is read") {
  const auto decoded =
      decode_text<Customer>(R"({"flags":[true],"home":[],"scores":{},"work":"w"})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues ==
        Issues{
            {.kind = IssueKind::wrong_type,
             .path = {"home"},
             .reason = "must be an object"},
            {.kind = IssueKind::wrong_type,
             .path = {"work"},
             .reason = "must be an object"},
            {.kind = IssueKind::wrong_type,
             .path = {"scores"},
             .reason = "must be an array"},
            {.kind = IssueKind::wrong_size,
             .path = {"flags"},
             .reason = "must be an array of the declared fixed size"},
        });
  CHECK(decoded.error().model_message == "$.home must be an object\n"
                                         "$.work must be an object\n"
                                         "$.scores must be an array\n"
                                         "$.flags must be an array of the declared "
                                         "fixed size");

  // A fixed-size array's two failures share their text but not their kind.
  const auto not_array =
      decode_text<Customer>(R"({"flags":{},"home":{"city":""},"scores":[]})");
  REQUIRE_FALSE(not_array);
  CHECK(not_array.error().issues ==
        Issues{{.kind = IssueKind::wrong_type,
                .path = {"flags"},
                .reason = "must be an array of the declared fixed size"}});
  CHECK(not_array.error().model_message ==
        "$.flags must be an array of the declared fixed size");
}

TEST_CASE("a variant reports its alternative's issues, or one issue for its tag") {
  const auto decoded = decode_text<Drawing>(
      R"({"highlight":{"radius":"big"},"shapes":[)"
      R"({"radius":"big","side":1,"type":"circle"},{"type":"hexagon","width":"w"},7,)"
      R"({"height":"h","type":"rectangle","width":"w"}]})");
  REQUIRE_FALSE(decoded);
  // With no alternative chosen, an object's other members are not checked: the
  // hexagon's width and the highlight's radius go unreported.
  CHECK(decoded.error().issues ==
        Issues{
            {.kind = IssueKind::unknown_member,
             .path = {"shapes", 0UZ},
             .reason = R"(contains unknown member "side")",
             .unknown_key = "side"},
            {.kind = IssueKind::wrong_type,
             .path = {"shapes", 0UZ, "radius"},
             .reason = "must be a number"},
            {.kind = IssueKind::unknown_tag,
             .path = {"shapes", 1UZ, "type"},
             .reason = "must be one of: circle, rectangle"},
            {.kind = IssueKind::wrong_type,
             .path = {"shapes", 2UZ},
             .reason = "must be an object"},
            {.kind = IssueKind::wrong_type,
             .path = {"shapes", 3UZ, "height"},
             .reason = "must be a number"},
            {.kind = IssueKind::wrong_type,
             .path = {"shapes", 3UZ, "width"},
             .reason = "must be a number"},
            {.kind = IssueKind::missing_tag,
             .path = {"highlight", "type"},
             .reason = "is a required member; must be one of: circle, rectangle"},
        });
  constexpr std::string_view message =
      "$.shapes[0] contains unknown member \"side\"\n"
      "$.shapes[0].radius must be a number\n"
      "$.shapes[1].type must be one of: circle, rectangle\n"
      "$.shapes[2] must be an object\n"
      "$.shapes[3].height must be a number\n"
      "$.shapes[3].width must be a number\n"
      "$.highlight.type is a required member; must be one of: circle, rectangle";
  CHECK(decoded.error().message == message);
  CHECK(decoded.error().model_message == message);

  // A tag that is not a string names no alternative either.
  const auto untyped = decode_text<Shape>(R"({"radius":"big","type":7})");
  REQUIRE_FALSE(untyped);
  CHECK(untyped.error().issues ==
        Issues{{.kind = IssueKind::unknown_tag,
                .path = {"type"},
                .reason = "must be one of: circle, rectangle"}});
}

TEST_CASE("text that is not JSON is one issue at the root") {
  // The reason says why and where reading stopped, with the column in code
  // points: the e with diaeresis is two bytes but one column.
  const auto decoded =
      decode_text<Account>("{\n  \"name\": \"Zo\xC3\xAB\" \"age\": 3\n}");
  REQUIRE_FALSE(decoded);
  const std::string where = "expected ',' or '}' at line 2, column 17";
  CHECK(decoded.error().location == schemacpp::JsonLocation{19, 2, 17});
  CHECK(decoded.error().json_error == schemacpp::JsonErrorKind::invalid_syntax);
  CHECK(decoded.error().issues == Issues{{.kind = IssueKind::invalid_json,
                                          .reason = "is not valid JSON: " + where}});
  CHECK(decoded.error().message == "JSON text is not valid JSON: " + where);
  CHECK(decoded.error().model_message == decoded.error().message);
}

TEST_CASE("decode() takes JSON text in each form it is held in, or a parsed view") {
  const auto zed = [](const schemacpp::Result<Renamed>& decoded) {
    REQUIRE(decoded);
    return decoded->zed;
  };
  schemacpp::Json json{.text = R"({"a_first":"json"})"};
  const schemacpp::Json& const_json = json;
  std::string text = R"({"a_first":"string"})";
  const std::string_view view = R"({"a_first":"view"})";
  const char* const pointer = R"({"a_first":"pointer"})";
  const auto parsed = schemacpp::JsonView::parse(R"({"a_first":"parsed"})");
  REQUIRE(parsed);

  CHECK(zed(schemacpp::decode<Renamed>(json)) == "json");
  CHECK(zed(schemacpp::decode<Renamed>(const_json)) == "json");
  CHECK(zed(schemacpp::decode<Renamed>(schemacpp::Json{.text = json.text})) == "json");
  CHECK(zed(schemacpp::decode<Renamed>(text)) == "string");
  CHECK(zed(schemacpp::decode<Renamed>(std::string{text})) == "string");
  CHECK(zed(schemacpp::decode<Renamed>(view)) == "view");
  CHECK(zed(schemacpp::decode<Renamed>(pointer)) == "pointer");
  CHECK(zed(schemacpp::decode<Renamed>(R"({"a_first":"literal"})")) == "literal");
  CHECK(zed(schemacpp::decode<Renamed>(*parsed)) == "parsed");
  CHECK(zed(schemacpp::decode<Renamed>(schemacpp::JsonView{*parsed})) == "parsed");

  // Only the viewed characters are read, so a view into a larger buffer ends
  // where the view does.
  const std::string_view buffer = "[1,2] and more";
  CHECK(schemacpp::decode<std::vector<int>>(buffer.substr(0, 5)).value() ==
        std::vector<int>{1, 2});
}

TEST_CASE("decode() reports the same failures for JSON text as for a Json") {
  for (const std::string_view text : {R"({"name":)", "[]", R"({"a_first":1})"}) {
    const auto from_text = schemacpp::decode<Renamed>(text);
    const auto from_json =
        schemacpp::decode<Renamed>(schemacpp::Json{.text = std::string{text}});
    REQUIRE_FALSE(from_text);
    REQUIRE_FALSE(from_json);
    CHECK(from_text.error().message == from_json.error().message);
    CHECK(from_text.error().model_message == from_json.error().model_message);
    CHECK(from_text.error().issues == from_json.error().issues);
  }

  const auto truncated = schemacpp::decode<Account>(R"({"name":)");
  REQUIRE_FALSE(truncated);
  const std::string where = "unexpected end of input at line 1, column 9";
  CHECK(truncated.error().json_error ==
        schemacpp::JsonErrorKind::unexpected_end_of_input);
  CHECK(truncated.error().issues == Issues{{.kind = IssueKind::invalid_json,
                                            .reason = "is not valid JSON: " + where}});
  CHECK(truncated.error().message == "JSON text is not valid JSON: " + where);
  CHECK(truncated.error().model_message == truncated.error().message);
}

TEST_CASE("decode<Json>() reads text, a Json, and a view as the same value") {
  // A Json argument is JSON text to parse, not the value to return, so decoding
  // it into a Json validates it and captures its trimmed source text as
  // decoding any other text does.
  constexpr std::string_view text = R"(  {"b":[1, 2.50],"a":null}  )";
  constexpr std::string_view expected = R"({"b":[1, 2.50],"a":null})";
  const auto parsed = schemacpp::JsonView::parse(text);
  REQUIRE(parsed);

  CHECK(schemacpp::decode<schemacpp::Json>(text)->text == expected);
  CHECK(schemacpp::decode<schemacpp::Json>(std::string{text})->text == expected);
  CHECK(schemacpp::decode<schemacpp::Json>(schemacpp::Json{.text = std::string{text}})
            ->text == expected);
  CHECK(schemacpp::decode<schemacpp::Json>(*parsed)->text == expected);
  CHECK_FALSE(schemacpp::decode<schemacpp::Json>("{"));
}

TEST_CASE("paths quote keys that are not identifiers") {
  const auto decoded =
      decode_text<Awkward>(R"({"\"]":0,"a.b":[1,"x"],"content-type":1,"x.y":2})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues == Issues{
                                      {.kind = IssueKind::unknown_member,
                                       .reason = R"(contains unknown member "x.y")",
                                       .unknown_key = "x.y"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"content-type"},
                                       .reason = "must be a string"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"a.b", 1UZ},
                                       .reason = "must be an integer"},
                                      {.kind = IssueKind::wrong_type,
                                       .path = {"\"]"},
                                       .reason = "must be a boolean"},
                                  });
  CHECK(decoded.error().model_message == R"($ contains unknown member "x.y")"
                                         "\n"
                                         R"($["content-type"] must be a string)"
                                         "\n"
                                         R"($["a.b"][1] must be an integer)"
                                         "\n"
                                         R"($["\"]"] must be a boolean)");

  // An encode failure spells its path the same way, and is no decode issue.
  const auto encoded = schemacpp::encode(
      AwkwardNumber{.value = std::numeric_limits<double>::infinity()});
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == R"($["a.b"] must be finite)");
  CHECK(encoded.error().model_message.empty());
  CHECK(encoded.error().issues.empty());
}

TEST_CASE("decoding reports at most max_issues issues, then says it stopped") {
  static_assert(schemacpp::max_issues == 64);
  const auto check_reported = [](const std::size_t count) {
    INFO(count << " wrong values");
    const auto decoded =
        decode_text<Bulk>(R"({"after":"","values":)" + wrong_values(count) + "}");
    REQUIRE_FALSE(decoded);
    const auto& error = decoded.error();
    const std::size_t reported = std::min(count, schemacpp::max_issues);
    REQUIRE(error.issues.size() == reported);
    CHECK(error.truncated == (count > schemacpp::max_issues));
    for (std::size_t index = 0; index < reported; ++index) {
      CHECK(error.issues[index] == schemacpp::Issue{.kind = IssueKind::wrong_type,
                                                    .path = {"values", index},
                                                    .reason = "must be an integer"});
    }
    const auto expected =
        count > schemacpp::max_issues
            ? wrong_value_lines(reported) + "\n" + std::string{stopped_line}
            : wrong_value_lines(reported);
    CHECK(error.message == expected);
    CHECK(error.model_message == expected);
    return error;
  };
  check_reported(schemacpp::max_issues - 1);
  check_reported(schemacpp::max_issues);
  const auto stopped = check_reported(schemacpp::max_issues + 1);
  // Hostile input reports exactly what one issue too many does.
  const auto hostile = check_reported(100'000);
  CHECK(hostile.issues == stopped.issues);
  CHECK(hostile.message == stopped.message);
}

TEST_CASE("an issue past max_issues stops the whole decode") {
  // Below the limit, the missing `after` is the 64th issue and is reported.
  const auto at_limit = decode_text<Bulk>(R"({"values":)" + wrong_values(63) + "}");
  REQUIRE_FALSE(at_limit);
  REQUIRE(at_limit.error().issues.size() == schemacpp::max_issues);
  CHECK(at_limit.error().issues.back() ==
        schemacpp::Issue{.kind = IssueKind::missing_member,
                         .path = {"after"},
                         .reason = "is a required member"});
  CHECK(at_limit.error().message ==
        wrong_value_lines(63) + "\n$.after is a required member");

  // At it, the missing `after` is the 65th, a sibling of the array that filled
  // the report, and the decode stops there.
  const auto past_limit = decode_text<Bulk>(R"({"values":)" + wrong_values(64) + "}");
  REQUIRE_FALSE(past_limit);
  CHECK(past_limit.error().issues.size() == schemacpp::max_issues);
  CHECK(past_limit.error().message ==
        wrong_value_lines(64) + "\n" + std::string{stopped_line});

  // Unknown members count too, and stop the decode before any declared member.
  // Three-digit keys visit in the order they are written.
  std::string unknown{"{"};
  for (std::size_t index = 0; index <= schemacpp::max_issues; ++index) {
    unknown.append(index == 0 ? "" : ",")
        .append("\"k" + std::to_string(100 + index) + "\":0");
  }
  unknown.push_back('}');
  const auto crowded = decode_text<Bulk>(unknown);
  REQUIRE_FALSE(crowded);
  REQUIRE(crowded.error().issues.size() == schemacpp::max_issues);
  CHECK(crowded.error().issues.back() ==
        schemacpp::Issue{.kind = IssueKind::unknown_member,
                         .reason = R"(contains unknown member "k163")",
                         .unknown_key = "k163"});
  CHECK(crowded.error().message.ends_with("\n$ contains unknown member \"k163\"\n" +
                                          std::string{stopped_line}));
}

// ---- Indirection -------------------------------------------------------------

namespace {

struct Boxed {
  std::optional<std::indirect<Shape>> highlight;
  std::indirect<Renamed> renamed;
};

struct Unboxed {
  std::optional<Shape> highlight;
  Renamed renamed;
};

struct OptionalInside {
  std::indirect<std::optional<int>> value;
};

// Decoding accepts any allocator it can default-construct, as for std::vector.
struct Pooled {
  std::pmr::indirect<int> value;
};

// An allocator that must be given the resource it allocates from.
template <typename Value> class BoundAllocator {
public:
  using value_type = Value;

  explicit BoundAllocator(std::pmr::memory_resource& resource) noexcept
      : resource_{&resource} {}
  template <typename Other>
  // NOLINTNEXTLINE(google-explicit-constructor): allocators rebind implicitly.
  BoundAllocator(const BoundAllocator<Other>& other) noexcept
      : resource_{other.resource()} {}

  [[nodiscard]] Value* allocate(const std::size_t count) {
    return static_cast<Value*>(
        resource_->allocate(count * sizeof(Value), alignof(Value)));
  }
  void deallocate(Value* const pointer, const std::size_t count) noexcept {
    resource_->deallocate(pointer, count * sizeof(Value), alignof(Value));
  }
  [[nodiscard]] std::pmr::memory_resource* resource() const noexcept {
    return resource_;
  }
  friend bool operator==(const BoundAllocator&, const BoundAllocator&) = default;

private:
  std::pmr::memory_resource* resource_;
};

struct Bound {
  std::indirect<int, BoundAllocator<int>> value;
};

} // namespace

static_assert(schemacpp::SupportedValue<Boxed>);
static_assert(!schemacpp::SupportedValue<OptionalInside>);
static_assert(
    !schemacpp::SupportedValue<std::optional<std::indirect<std::optional<int>>>>);
static_assert(schemacpp::SupportedValue<Pooled>);
// Encoding only reads, so it takes an allocator that decoding cannot construct.
static_assert(schemacpp::Encodable<Bound>);
static_assert(!schemacpp::Decodable<Bound>);

static_assert(mentions(schemacpp::supported_value_diagnostic<OptionalInside>(),
                       "OptionalInside::value: std::indirect<std::optional<int> > "
                       "nests std::optional inside std::indirect; "
                       "std::optional<std::indirect<T>> is the nullable form"));
static_assert(mentions(schemacpp::decodable_diagnostic<Bound>(),
                       "Bound::value: std::indirect<int, "
                       "{anonymous}::BoundAllocator<int> > must be default-"
                       "constructible, move-constructible, and move-assignable"));

// An indirect has the schema of the value it owns, and an optional one joins null
// to a variant's alternatives as an optional variant does.
static_assert(schemacpp::schema_v<Boxed> == schemacpp::schema_v<Unboxed>);
static_assert(
    schemacpp::schema_v<Pooled> ==
    R"({"additionalProperties":false,"properties":{"value":{"type":"integer"}},"required":["value"],"type":"object"})");

TEST_CASE("std::indirect encodes and decodes as the value it owns") {
  const Boxed boxed{
      .highlight = std::indirect<Shape>(Shape{Circle{.radius = 1}}),
      .renamed = std::indirect<Renamed>(Renamed{.limit = 5, .zed = "z"}),
  };
  const Unboxed unboxed{
      .highlight = Shape{Circle{.radius = 1}},
      .renamed = Renamed{.limit = 5, .zed = "z"},
  };
  const auto text = std::string{R"({"highlight":{"radius":1,"type":"circle"},)"
                                R"("renamed":{"a_first":"z","max_tokens":5}})"};
  CHECK(schemacpp::encode(boxed)->text == text);
  CHECK(schemacpp::encode(unboxed)->text == text);

  const auto decoded = decode_text<Boxed>(text);
  REQUIRE(decoded);
  CHECK(std::get<Circle>(**decoded->highlight).radius == 1.0);
  CHECK(decoded->renamed->zed == "z");
  CHECK_FALSE(decode_text<Boxed>(R"({"highlight":null,"renamed":{"a_first":"y"}})")
                  ->highlight.has_value());

  const auto failed = decode_text<Boxed>(
      R"({"highlight":{"type":"hexagon"},"renamed":{"a_first":"y"}})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message ==
        "$.highlight.type must be one of: circle, rectangle");

  const auto pooled = decode_text<Pooled>(R"({"value":7})");
  REQUIRE(pooled);
  CHECK(*pooled->value == 7);
  CHECK(schemacpp::encode(*pooled)->text == R"({"value":7})");

  std::pmr::monotonic_buffer_resource resource{};
  const Bound bound{.value = std::indirect<int, BoundAllocator<int>>(
                        std::allocator_arg, BoundAllocator<int>{resource}, 3)};
  CHECK(schemacpp::encode(bound)->text == R"({"value":3})");
}

TEST_CASE("encoding reports a std::indirect left valueless by a move") {
  Boxed boxed{
      .highlight = std::nullopt,
      .renamed = std::indirect<Renamed>(Renamed{.limit = 5, .zed = "z"}),
  };
  const auto taken = std::move(boxed.renamed);
  REQUIRE(boxed.renamed.valueless_after_move());

  const auto encoded = schemacpp::encode(boxed);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message ==
        "$.renamed is a std::indirect left valueless by a move");
  CHECK(encoded.error().model_message.empty());
  CHECK(taken->zed == "z");
}

// ---- Recursive models --------------------------------------------------------

// Named rather than anonymous, so the schema definition names below read as a
// program's own would.
namespace recursive {

// A tree: std::vector allows an incomplete element type.
struct Category {
  std::vector<Category> children;
  std::string name;
};

// A linked list, which ends where its optional is disengaged.
struct Chain {
  [[= schemacpp::skip_null]] std::optional<std::indirect<Chain>> next;
  int value{};
};

struct Employee;

struct Team {
  std::vector<Employee> members;
  std::string name;
};

struct Employee {
  std::optional<std::indirect<Team>> leads;
  std::string name;
};

// A variant alternative of the shape Chain has, which makes the variant's own
// conversions ask what Chain's do (decode_failed()).
struct[[= schemacpp::tag{"link"}]] Link {
  std::optional<std::indirect<Link>> next;
};

struct[[= schemacpp::tag{"end"}]] End {};

using Linked = std::variant<End, Link>;

// A recursive type below a root that is not.
struct Catalog {
  [[= schemacpp::description{"The top category"}]] Category root;
  std::string title;
};

// An expression tree. The leaf comes first, so a default-constructed Expression
// holds no further Expression.
struct Negate;
struct Sum;

struct[[= schemacpp::tag{"literal"}]] Literal {
  double value{};
};

using Expression = std::variant<Literal, Negate, Sum>;

struct[[= schemacpp::tag{"negate"}]] Negate {
  std::indirect<Expression> operand;
};

struct[[= schemacpp::tag{"sum"}]] Sum {
  std::vector<Expression> terms;
};

template <typename Value> struct Node {
  std::vector<Node> children;
  Value value{};
};

struct Forest {
  std::vector<Node<int>> numbers;
  std::optional<Node<std::string>> words;
};

// One identifier in two namespaces.
namespace other {
struct Category {
  std::vector<Category> children;
};
} // namespace other

struct Shelves {
  Category mine;
  other::Category theirs;
};

// A tagged class that recurses both as a variant alternative and as a plain
// value, so its schema needs both of its forms as definitions.
struct Folder;

struct[[= schemacpp::tag{"file"}]] File {
  std::string name;
};

using Entry = std::variant<File, Folder>;

struct[[= schemacpp::tag{"folder"}]] Folder {
  std::vector<Entry> entries;
  std::vector<Folder> folders;
};

struct Drive {
  Folder top;
};

// Cycles that hold no std::optional, std::vector, or later alternative.
struct Endless {
  std::indirect<Endless> next;
};

// Decoding constructs skipped state too, so an eager edge through it is a cycle.
struct SkippedEndless {
  [[= schemacpp::skip]] std::indirect<SkippedEndless> next{};
  int value{};
};

struct SkippedLazy {
  [[= schemacpp::skip]] std::optional<std::indirect<SkippedLazy>> next{};
  [[= schemacpp::skip]] std::shared_ptr<std::mutex> lock{};
  int value{};
};

struct Pong;

struct Ping {
  std::indirect<Pong> pong;
};

struct Pong {
  Ping ping;
};

struct Halves {
  std::array<std::indirect<Halves>, 2> halves;
};

struct Wrapped;

using WrappedFirst = std::variant<Wrapped, Literal>;

struct[[= schemacpp::tag{"wrapped"}]] Wrapped {
  std::indirect<WrappedFirst> inner;
};

// A reference always binds to something, so a chain of them closes on itself.
struct Ring {
  const Ring& next;
};

// Cycles that end: an empty std::array holds nothing, and a vector may be empty.
struct NoHalves {
  std::array<std::indirect<NoHalves>, 0> none;
};

struct Rows {
  std::array<std::vector<Rows>, 2> rows;
};

// Spin<1> and Spin<-1> contain each other, and the sign tells their names apart.
template <int Sign> struct Spin {
  std::vector<Spin<-Sign>> flipped;
};

struct Spins {
  Spin<1> up;
};

// Every kind of template argument that a definition name spells.
enum class Axis : std::uint8_t {
  rows,
  columns,
};

template <typename Element, int Offset, Axis Along, bool Dense, char Mark> struct Grid {
  std::vector<Grid> cells;
};

template <typename... Tags> struct Marked {
  std::vector<Marked> marks;
};

template <typename Value> struct Outer {
  struct Inner {
    std::vector<Inner> more;
  };
};

template <std::int64_t Low, std::uint64_t High> struct Range {
  std::vector<Range> parts;
};

struct Spelled {
  Grid<std::array<std::optional<std::uint8_t>, 2>, -2, Axis::columns, true, 'x'> grid;
  Marked<std::variant<Literal, Sum>, std::indirect<double>, std::vector<char>,
         std::inplace_vector<bool, 4>, std::string, long>
      marked;
  Outer<float>::Inner inner;
  Range<std::numeric_limits<std::int64_t>::min(),
        std::numeric_limits<std::uint64_t>::max()>
      range;
};

// long and long long have one width, and so one name.
template <typename Integer> struct Tally {
  std::vector<Tally> parts;
  Integer count{};
};

struct Tallies {
  Tally<long> wide;
  Tally<long long> wider;
};

// Recursive types whose names cannot be spelled.
template <typename Tag> struct Tagged {
  std::vector<Tagged> children;
};

struct Pointed {
  Tagged<int*> tagged;
};

template <double Scale> struct Scaled {
  std::vector<Scaled> parts;
};

struct Scales {
  Scaled<0.5> half;
};

struct Größe {
  std::vector<Größe> parts;
};

struct Sizes {
  Größe size;
};

// A recursive value that splices raw JSON.
struct Noted {
  [[= schemacpp::skip_null]] std::optional<std::indirect<Noted>> next;
  schemacpp::Json note;
};

} // namespace recursive

namespace {

// An anonymous namespace is part of the qualified name a definition derives.
struct Outline {
  std::vector<Outline> sections;
};

struct Report {
  Outline outline;
};

// A class local to a function has no stable name.
consteval std::string_view local_definition_diagnostic() {
  struct Local {
    std::vector<Local> more;
  };
  struct Holder {
    Local local;
  };
  return schemacpp::supported_value_diagnostic<Holder>();
}

// A chain of `length` links, valued from `length - 1` at its head down to 0.
[[nodiscard]] recursive::Chain chain_of(const std::size_t length) {
  recursive::Chain head{.next = std::nullopt, .value = 0};
  for (int value = 1; std::cmp_less(value, length); ++value) {
    recursive::Chain link{.next = std::indirect<recursive::Chain>(std::move(head)),
                          .value = value};
    head = std::move(link);
  }
  return head;
}

// The canonical text of chain_of(length), with `last` as its last link.
[[nodiscard]] std::string chain_text(const std::size_t length,
                                     const std::string_view last = R"({"value":0})") {
  std::string text{};
  for (std::size_t link = 1; link < length; ++link) {
    text += R"({"next":)";
  }
  text += last;
  for (std::size_t value = 1; value < length; ++value) {
    text += R"(,"value":)" + std::to_string(value) + "}";
  }
  return text;
}

// A Noted chain of `length` links. Each note is 0, except the last link's, which is
// `last`.
[[nodiscard]] recursive::Noted noted_chain(const std::size_t length, std::string last) {
  recursive::Noted head{.next = std::nullopt, .note = {.text = std::move(last)}};
  for (std::size_t link = 1; link < length; ++link) {
    recursive::Noted outer{.next = std::indirect<recursive::Noted>(std::move(head)),
                           .note = {.text = "0"}};
    head = std::move(outer);
  }
  return head;
}

} // namespace

static_assert(schemacpp::SupportedValue<recursive::Category>);
static_assert(schemacpp::ToolArguments<recursive::Category>);
static_assert(schemacpp::SupportedValue<recursive::Chain>);
static_assert(schemacpp::SupportedValue<recursive::Team>);
static_assert(schemacpp::SupportedValue<recursive::Employee>);
static_assert(schemacpp::SupportedValue<recursive::Catalog>);
static_assert(schemacpp::SupportedValue<recursive::Expression>);
static_assert(schemacpp::SupportedValue<recursive::Forest>);
static_assert(schemacpp::SupportedValue<recursive::Shelves>);
static_assert(schemacpp::SupportedValue<recursive::Drive>);
static_assert(schemacpp::SupportedValue<recursive::NoHalves>);
static_assert(schemacpp::SupportedValue<recursive::Rows>);
static_assert(schemacpp::SupportedValue<std::indirect<recursive::Chain>>);

static_assert(!schemacpp::SupportedValue<recursive::Endless>);
static_assert(!schemacpp::Encodable<recursive::Endless>);
static_assert(!schemacpp::Decodable<recursive::SkippedEndless>);
static_assert(schemacpp::Encodable<recursive::SkippedEndless>);
static_assert(schemacpp::Decodable<recursive::SkippedLazy>);
static_assert(schemacpp::SupportedValue<recursive::SkippedLazy>);
static_assert(
    mentions(schemacpp::decodable_diagnostic<recursive::SkippedEndless>(),
             "recursive::SkippedEndless::next: recursive::SkippedEndless contains "
             "itself through no std::optional, std::vector, or variant alternative "
             "after the first, so default-constructing it, as decoding does, never "
             "ends"));
static_assert(!schemacpp::SupportedValue<recursive::Ping>);
static_assert(!schemacpp::SupportedValue<recursive::Halves>);
// Encoding builds nothing, so a variant to encode may hold its later alternative.
static_assert(!schemacpp::Decodable<recursive::WrappedFirst>);
static_assert(schemacpp::Encodable<recursive::WrappedFirst>);
static_assert(!schemacpp::Encodable<recursive::Ring>);
static_assert(schemacpp::SupportedValue<recursive::Spins>);
static_assert(schemacpp::SupportedValue<recursive::Spelled>);
// Only a schema needs names: the rest of the codec takes these types.
static_assert(sizeof(long) == sizeof(long long));
static_assert(!schemacpp::SupportedValue<recursive::Tallies>);
static_assert(schemacpp::Decodable<recursive::Tallies>);
static_assert(!schemacpp::SupportedValue<recursive::Pointed>);
static_assert(schemacpp::Decodable<recursive::Pointed>);
static_assert(!schemacpp::SupportedValue<recursive::Scales>);
static_assert(!schemacpp::SupportedValue<recursive::Sizes>);
// A recursive root needs no name of its own.
static_assert(schemacpp::SupportedValue<recursive::Tagged<int*>>);
// A Json payload has a schema, so a recursive type that holds one does too.
static_assert(schemacpp::Encodable<recursive::Noted>);
static_assert(schemacpp::SupportedValue<recursive::Noted>);

// The diagnostics agree with the concepts for recursive types too.
static_assert(schemacpp::supported_value_diagnostic<recursive::Category>().empty());
static_assert(schemacpp::tool_arguments_diagnostic<recursive::Category>().empty());
static_assert(schemacpp::decodable_diagnostic<recursive::Expression>().empty());
static_assert(schemacpp::encodable_diagnostic<recursive::WrappedFirst>().empty());
static_assert(schemacpp::encodable_diagnostic<recursive::Noted>().empty());

// keys_v and tags_v list the wire names of a recursive type as of any other type.
static_assert(keys_are<recursive::Category>({"children", "name"}));
static_assert(keys_are<recursive::Chain>({"next", "value"}));
static_assert(keys_are<recursive::Folder>({"entries", "folders"}));
static_assert(tags_are<recursive::Expression>({"literal", "negate", "sum"}));
static_assert(tags_are<recursive::Entry>({"file", "folder"}));

static_assert(
    mentions(schemacpp::supported_value_diagnostic<recursive::Endless>(),
             "recursive::Endless::next: recursive::Endless contains itself through no "
             "std::optional, std::vector, or variant alternative after the first, so "
             "default-constructing it, as decoding does, never ends"));
static_assert(mentions(
    schemacpp::encodable_diagnostic<recursive::Endless>(),
    "recursive::Endless::next: recursive::Endless contains itself through no "
    "std::optional, std::vector, or variant, so every value of it is infinite or "
    "cyclic and cannot be JSON"));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Ping>(),
                       "recursive::Ping::pong.ping: recursive::Ping contains itself"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<recursive::Halves>(),
             "recursive::Halves::halves[]: recursive::Halves contains itself"));
static_assert(
    mentions(schemacpp::decodable_diagnostic<recursive::WrappedFirst>(),
             "recursive::Wrapped::inner<recursive::Wrapped>: recursive::Wrapped "
             "contains itself through no std::optional, std::vector, or variant "
             "alternative after the first"));
static_assert(mentions(schemacpp::encodable_diagnostic<recursive::Ring>(),
                       "recursive::Ring::next: recursive::Ring contains itself through "
                       "no std::optional, std::vector, or variant"));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Tallies>(),
                       "recursive::Tallies has the recursive types recursive::Tally<"));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Tallies>(),
                       ", which both map to the schema definition name "
                       "\"recursive.Tally-int64\""));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Pointed>(),
                       "recursive::Pointed has the recursive type "
                       "recursive::Tagged<int*>, which no schema definition name can "
                       "spell: int* is not a type that a definition name spells"));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Scales>(),
                       ", which no schema definition name can spell: "));
static_assert(mentions(schemacpp::supported_value_diagnostic<recursive::Scales>(),
                       " is not a constant that a definition name spells; an argument "
                       "constant must be an integer, a bool, or an enumerator"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<recursive::Sizes>(),
             "recursive::Sizes has the recursive type recursive::Größe, which "
             "no schema definition name can spell: recursive::Größe has a "
             "name that is not ASCII letters, digits, and '_'"));
static_assert(mentions(local_definition_diagnostic(),
                       "Local is local to a function; declare it in a namespace"));

// A recursive root refers to itself as "#", and keeps "type":"object" at the top.
static_assert(
    schemacpp::schema_v<recursive::Category> ==
    R"({"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#"},"type":"array"},"name":{"type":"string"}},"required":["children","name"],"type":"object"})");
static_assert(schemacpp::input_schema_v<recursive::Category> ==
              schemacpp::schema_v<recursive::Category>);
static_assert(schemacpp::schema_v<std::indirect<recursive::Category>> ==
              schemacpp::schema_v<recursive::Category>);

static_assert(
    schemacpp::schema_v<recursive::Chain> ==
    R"({"additionalProperties":false,"properties":{"next":{"anyOf":[{"$ref":"#"},{"type":"null"}]},"value":{"default":0,"type":"integer"}},"required":[],"type":"object"})");

// Below a root that is not recursive, the same type is a definition.
static_assert(
    schemacpp::schema_v<std::vector<recursive::Chain>> ==
    R"({"$defs":{"recursive.Chain":{"additionalProperties":false,"properties":{"next":{"anyOf":[{"$ref":"#/$defs/recursive.Chain"},{"type":"null"}]},"value":{"default":0,"type":"integer"}},"required":[],"type":"object"}},"items":{"$ref":"#/$defs/recursive.Chain"},"type":"array"})");

static_assert(
    schemacpp::schema_v<recursive::Team> ==
    R"({"$defs":{"recursive.Employee":{"additionalProperties":false,"properties":{"leads":{"anyOf":[{"$ref":"#"},{"type":"null"}]},"name":{"type":"string"}},"required":["leads","name"],"type":"object"}},"additionalProperties":false,"properties":{"members":{"items":{"$ref":"#/$defs/recursive.Employee"},"type":"array"},"name":{"type":"string"}},"required":["members","name"],"type":"object"})");

// A description stays beside the reference it describes.
static_assert(
    schemacpp::schema_v<recursive::Catalog> ==
    R"({"$defs":{"recursive.Category":{"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#/$defs/recursive.Category"},"type":"array"},"name":{"type":"string"}},"required":["children","name"],"type":"object"}},"additionalProperties":false,"properties":{"root":{"$ref":"#/$defs/recursive.Category","description":"The top category"},"title":{"type":"string"}},"required":["root","title"],"type":"object"})");

// Only the alternatives that recurse are definitions; the leaf stays in place.
static_assert(
    schemacpp::schema_v<recursive::Expression> ==
    R"({"$defs":{"recursive.Negate":{"additionalProperties":false,"properties":{"operand":{"anyOf":[{"additionalProperties":false,"properties":{"type":{"enum":["literal"],"type":"string"},"value":{"default":0,"type":"number"}},"required":["type"],"type":"object"},{"$ref":"#/$defs/recursive.Negate"},{"$ref":"#/$defs/recursive.Sum"}]},"type":{"enum":["negate"],"type":"string"}},"required":["operand","type"],"type":"object"},"recursive.Sum":{"additionalProperties":false,"properties":{"terms":{"items":{"anyOf":[{"additionalProperties":false,"properties":{"type":{"enum":["literal"],"type":"string"},"value":{"default":0,"type":"number"}},"required":["type"],"type":"object"},{"$ref":"#/$defs/recursive.Negate"},{"$ref":"#/$defs/recursive.Sum"}]},"type":"array"},"type":{"enum":["sum"],"type":"string"}},"required":["terms","type"],"type":"object"}},"anyOf":[{"additionalProperties":false,"properties":{"type":{"enum":["literal"],"type":"string"},"value":{"default":0,"type":"number"}},"required":["type"],"type":"object"},{"$ref":"#/$defs/recursive.Negate"},{"$ref":"#/$defs/recursive.Sum"}]})");

static_assert(
    schemacpp::schema_v<recursive::Forest> ==
    R"({"$defs":{"recursive.Node-int32":{"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#/$defs/recursive.Node-int32"},"type":"array"},"value":{"default":0,"type":"integer"}},"required":["children"],"type":"object"},"recursive.Node-string":{"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#/$defs/recursive.Node-string"},"type":"array"},"value":{"default":"","type":"string"}},"required":["children"],"type":"object"}},"additionalProperties":false,"properties":{"numbers":{"items":{"$ref":"#/$defs/recursive.Node-int32"},"type":"array"},"words":{"anyOf":[{"$ref":"#/$defs/recursive.Node-string"},{"type":"null"}]}},"required":["numbers","words"],"type":"object"})");

static_assert(
    schemacpp::schema_v<recursive::Shelves> ==
    R"({"$defs":{"recursive.Category":{"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#/$defs/recursive.Category"},"type":"array"},"name":{"type":"string"}},"required":["children","name"],"type":"object"},"recursive.other.Category":{"additionalProperties":false,"properties":{"children":{"items":{"$ref":"#/$defs/recursive.other.Category"},"type":"array"}},"required":["children"],"type":"object"}},"additionalProperties":false,"properties":{"mine":{"$ref":"#/$defs/recursive.Category"},"theirs":{"$ref":"#/$defs/recursive.other.Category"}},"required":["mine","theirs"],"type":"object"})");

static_assert(
    schemacpp::schema_v<recursive::Drive> ==
    R"({"$defs":{"recursive.Folder":{"additionalProperties":false,"properties":{"entries":{"items":{"anyOf":[{"additionalProperties":false,"properties":{"name":{"type":"string"},"type":{"enum":["file"],"type":"string"}},"required":["name","type"],"type":"object"},{"$ref":"#/$defs/recursive.Folder"}]},"type":"array"},"folders":{"items":{"$ref":"#/$defs/recursive.Folder-untagged"},"type":"array"},"type":{"enum":["folder"],"type":"string"}},"required":["entries","folders","type"],"type":"object"},"recursive.Folder-untagged":{"additionalProperties":false,"properties":{"entries":{"items":{"anyOf":[{"additionalProperties":false,"properties":{"name":{"type":"string"},"type":{"enum":["file"],"type":"string"}},"required":["name","type"],"type":"object"},{"$ref":"#/$defs/recursive.Folder"}]},"type":"array"},"folders":{"items":{"$ref":"#/$defs/recursive.Folder-untagged"},"type":"array"}},"required":["entries","folders"],"type":"object"}},"additionalProperties":false,"properties":{"top":{"$ref":"#/$defs/recursive.Folder-untagged"}},"required":["top"],"type":"object"})");

static_assert(
    schemacpp::schema_v<Report> ==
    R"({"$defs":{"anonymous.Outline":{"additionalProperties":false,"properties":{"sections":{"items":{"$ref":"#/$defs/anonymous.Outline"},"type":"array"}},"required":["sections"],"type":"object"}},"additionalProperties":false,"properties":{"outline":{"$ref":"#/$defs/anonymous.Outline"}},"required":["outline"],"type":"object"})");

// The sign marker keeps Spin<1> and Spin<-1> apart.
static_assert(
    schemacpp::schema_v<recursive::Spins> ==
    R"({"$defs":{"recursive.Spin-1":{"additionalProperties":false,"properties":{"flipped":{"items":{"$ref":"#/$defs/recursive.Spin-minus1"},"type":"array"}},"required":["flipped"],"type":"object"},"recursive.Spin-minus1":{"additionalProperties":false,"properties":{"flipped":{"items":{"$ref":"#/$defs/recursive.Spin-1"},"type":"array"}},"required":["flipped"],"type":"object"}},"additionalProperties":false,"properties":{"up":{"$ref":"#/$defs/recursive.Spin-1"}},"required":["up"],"type":"object"})");

static_assert(mentions(schemacpp::schema_v<recursive::Spelled>,
                       R"("$ref":"#/$defs/recursive.Grid-array-optional-uint8-2-)"
                       R"(minus2-columns-true-120")"));
static_assert(mentions(
    schemacpp::schema_v<recursive::Spelled>,
    R"("$ref":"#/$defs/recursive.Marked-variant-recursive.Literal-)"
    R"(recursive.Sum-indirect-double-vector-char-inplace_vector-bool-4-string-int64")"));
static_assert(mentions(schemacpp::schema_v<recursive::Spelled>,
                       R"("$ref":"#/$defs/recursive.Outer-float.Inner")"));
static_assert(mentions(schemacpp::schema_v<recursive::Spelled>,
                       R"("$ref":"#/$defs/recursive.Range-minus9223372036854775808-)"
                       R"(18446744073709551615")"));

using PatchTree = recursive::Node<schemacpp::patch_t<recursive::Literal>>;
static_assert(mentions(schemacpp::schema_v<std::vector<PatchTree>>,
                       R"("$ref":"#/$defs/recursive.Node-patch-recursive.Literal")"));

TEST_CASE("a recursive tree round trips and reports failures deep inside it") {
  const auto text = std::string{
      R"({"children":[{"children":[{"children":[],"name":"c"}],"name":"b"}],"name":"a"})"};
  const auto decoded = decode_text<recursive::Category>(text);
  REQUIRE(decoded);
  REQUIRE(decoded->children.size() == 1);
  CHECK(decoded->children[0].children[0].name == "c");
  CHECK(schemacpp::encode(*decoded)->text == text);

  auto failed = decode_text<recursive::Category>(
      R"({"children":[{"children":[{"children":[],"name":7}],"name":"b"}],"name":"a"})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message ==
        "$.children[0].children[0].name must be a string");
  failed =
      decode_text<recursive::Category>(R"({"children":[{"name":"b"}],"name":"a"})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message == "$.children[0].children is a required member");
}

TEST_CASE("issues deep in a recursive tree are each reported at their path") {
  const auto failed = decode_text<recursive::Category>(
      R"({"children":[{"children":[],"name":1},{"children":[],"name":2}],"name":3})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().issues.size() == 3);
  CHECK(failed.error().model_message == "$.children[0].name must be a string\n"
                                        "$.children[1].name must be a string\n"
                                        "$.name must be a string");
}

TEST_CASE("results of recursive types fail without asking how a failure converts") {
  const auto linked =
      decode_text<recursive::Linked>(R"({"next":{"next":null},"type":"link"})");
  REQUIRE(linked);
  CHECK(std::get<recursive::Link>(*linked).next.has_value());
  const auto bad_link =
      decode_text<recursive::Linked>(R"({"next":{"next":7},"type":"link"})");
  REQUIRE_FALSE(bad_link);
  CHECK(bad_link.error().model_message == "$.next.next must be an object");

  const auto bad_optional =
      decode_text<std::optional<recursive::Chain>>(R"({"value":"one"})");
  REQUIRE_FALSE(bad_optional);
  CHECK(bad_optional.error().model_message == "$.value must be an integer");
  const auto bad_array = decode_text<std::array<recursive::Chain, 1>>(R"([[]])");
  REQUIRE_FALSE(bad_array);
  CHECK(bad_array.error().model_message == "$[0] must be an object");
  const auto bad_vector = decode_text<std::vector<recursive::Chain>>("{}");
  REQUIRE_FALSE(bad_vector);
  CHECK(bad_vector.error().model_message == "$ must be an array");
}

TEST_CASE("a linked list ends at a disengaged optional, which skip_null omits") {
  const recursive::Chain chain{
      .next = std::indirect<recursive::Chain>(
          recursive::Chain{.next = std::nullopt, .value = 2}),
      .value = 1,
  };
  const auto text = std::string{R"({"next":{"value":2},"value":1})"};
  CHECK(schemacpp::encode(chain)->text == text);

  const auto decoded = decode_text<recursive::Chain>(text);
  REQUIRE(decoded);
  REQUIRE(decoded->next.has_value());
  CHECK((*decoded->next)->value == 2);
  CHECK_FALSE((*decoded->next)->next.has_value());
  CHECK(decode_text<recursive::Chain>(R"({"next":null,"value":1})"));

  const auto failed =
      decode_text<recursive::Chain>(R"({"next":{"next":{"value":"x"}},"value":1})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message == "$.next.next.value must be an integer");
}

TEST_CASE("mutually recursive aggregates round trip") {
  const auto text =
      std::string{R"({"members":[{"leads":{"members":[{"leads":null,)"
                  R"("name":"b"}],"name":"inner"},"name":"a"}],"name":"outer"})"};
  const auto decoded = decode_text<recursive::Team>(text);
  REQUIRE(decoded);
  REQUIRE(decoded->members[0].leads.has_value());
  CHECK((*decoded->members[0].leads)->members[0].name == "b");
  CHECK(schemacpp::encode(*decoded)->text == text);

  const auto failed = decode_text<recursive::Team>(
      R"({"members":[{"leads":{"members":[{"leads":null,"name":1}],"name":"t"},)"
      R"("name":"e"}],"name":"x"})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message ==
        "$.members[0].leads.members[0].name must be a string");
}

TEST_CASE("a recursive tagged variant decodes by tag at every depth") {
  const auto text = std::string{
      R"({"operand":{"terms":[{"type":"literal","value":1},{"operand":)"
      R"({"type":"literal","value":2},"type":"negate"}],"type":"sum"},"type":"negate"})"};
  const auto decoded = decode_text<recursive::Expression>(text);
  REQUIRE(decoded);
  const auto& sum =
      std::get<recursive::Sum>(*std::get<recursive::Negate>(*decoded).operand);
  REQUIRE(sum.terms.size() == 2);
  CHECK(std::get<recursive::Literal>(sum.terms[0]).value == 1.0);
  CHECK(std::get<recursive::Literal>(*std::get<recursive::Negate>(sum.terms[1]).operand)
            .value == 2.0);
  CHECK(schemacpp::encode(*decoded)->text == text);

  auto failed = decode_text<recursive::Expression>(
      R"({"operand":{"terms":[{"type":"literal"},{"type":"product"}],"type":"sum"},)"
      R"("type":"negate"})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message ==
        "$.operand.terms[1].type must be one of: literal, negate, sum");
  failed = decode_text<recursive::Expression>(R"({"type":"negate"})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message == "$.operand is a required member");
}

TEST_CASE("each specialization of a recursive template recurses on its own") {
  const auto text =
      std::string{R"({"numbers":[{"children":[{"children":[],"value":2}],)"
                  R"("value":1}],"words":{"children":[],"value":"w"}})"};
  const auto decoded = decode_text<recursive::Forest>(text);
  REQUIRE(decoded);
  CHECK(decoded->numbers[0].children[0].value == 2);
  CHECK(decoded->words->value == "w");
  CHECK(schemacpp::encode(*decoded)->text == text);

  const auto failed = decode_text<recursive::Forest>(
      R"({"numbers":[{"children":[{"children":[],"value":"2"}],"value":1}],"words":null})");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message ==
        "$.numbers[0].children[0].value must be an integer");
}

TEST_CASE("recursion nests as deep as the parser reads and no deeper") {
  // 256 links nest 256 objects, the parser's limit.
  const auto deepest = chain_text(256);
  const auto decoded = decode_text<recursive::Chain>(deepest);
  REQUIRE(decoded);
  CHECK(schemacpp::encode(*decoded)->text == deepest);
  CHECK(schemacpp::encode(chain_of(256))->text == deepest);

  std::string path = "$";
  for (std::size_t link = 1; link < 256; ++link) {
    path += ".next";
  }
  const auto failed =
      decode_text<recursive::Chain>(chain_text(256, R"({"value":"0"})"));
  REQUIRE_FALSE(failed);
  CHECK(failed.error().model_message == path + ".value must be an integer");

  // One link more is past the parser's limit, and the writer stops there too.
  const auto too_deep = decode_text<recursive::Chain>(chain_text(257));
  REQUIRE_FALSE(too_deep);
  // The 257th object opens after 256 openings of `{"next":`, eight bytes each.
  CHECK(too_deep.error().message ==
        "JSON text is not valid JSON: nesting deeper than 256 at line 1, column 2049");
  const auto encoded = schemacpp::encode(chain_of(257));
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message ==
        path + ".next is an array or object nested more than 256 deep, so the value "
               "cannot be JSON");
}

TEST_CASE("encode_verbatim() writes a recursive value as encode() does") {
  // A literal deep in the tree takes the number spelling of each writer.
  const recursive::Expression expression{recursive::Negate{
      .operand = std::indirect<recursive::Expression>(recursive::Expression{
          recursive::Sum{.terms = {recursive::Literal{.value = 1e-7}}}}),
  }};
  CHECK(schemacpp::encode_verbatim(expression)->text ==
        R"({"operand":{"terms":[{"type":"literal","value":1e-07}],"type":"sum"},)"
        R"("type":"negate"})");
  CHECK(schemacpp::encode(expression)->text ==
        R"({"operand":{"terms":[{"type":"literal","value":1E-7}],"type":"sum"},)"
        R"("type":"negate"})");
  CHECK(spelling_mismatch(expression) == std::nullopt);

  // Both spellings stop at the same depth, with the same failure.
  CHECK(schemacpp::encode_verbatim(chain_of(256))->text == chain_text(256));
  const auto encoded = schemacpp::encode(chain_of(257));
  const auto verbatim = schemacpp::encode_verbatim(chain_of(257));
  REQUIRE_FALSE(encoded);
  REQUIRE_FALSE(verbatim);
  CHECK(verbatim.error().message == encoded.error().message);
  CHECK(verbatim.error().model_message.empty());
}

TEST_CASE("payloads in a recursive value count toward its nesting") {
  const recursive::Noted noted{
      .next = std::indirect<recursive::Noted>(recursive::Noted{
          .next = std::nullopt, .note = {.text = R"({"b": 2, "a": 1.50})"}}),
      .note = {.text = "[ 1 ]"},
  };
  CHECK(schemacpp::encode_verbatim(noted)->text ==
        R"({"next":{"note":{"b": 2, "a": 1.50}},"note":[ 1 ]})");
  CHECK(schemacpp::encode(noted)->text ==
        R"({"next":{"note":{"a":1.5,"b":2}},"note":[1]})");

  // 256 links nest 256 objects, which the writer accepts. A payload that is an
  // array in the last link is one level more than the text may nest.
  CHECK(schemacpp::encode(noted_chain(256, "0")));
  CHECK(schemacpp::encode_verbatim(noted_chain(256, "0")));
  constexpr std::string_view reason =
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON";
  const auto encoded = schemacpp::encode(noted_chain(256, "[0]"));
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == reason);
  const auto verbatim = schemacpp::encode_verbatim(noted_chain(256, "[0]"));
  REQUIRE_FALSE(verbatim);
  CHECK(verbatim.error().message == reason);
}

namespace {

// Pseudo-random strings and payloads, many of them not UTF-8 or not JSON.
class Scramble {
public:
  [[nodiscard]] std::size_t pick(const std::size_t count) {
    return static_cast<std::size_t>(random_()) % count;
  }

  [[nodiscard]] std::string text() {
    constexpr std::array<std::string_view, 16> pieces{
        "plain text, long enough to scan by the word ",
        "\"",
        "\\",
        "\n",
        "\x01",
        "\x7f",
        "caf\xc3\xa9",
        "\xe2\x82\xac",
        "\xf0\x9f\x98\x80",
        "",
        "\xff",
        "\xc3",
        "\xe2\x82",
        "\xed\xa0\x80",
        "\xc0\x80",
        "\xf0\x9f\x98",
    };
    std::string built{};
    for (std::size_t count = pick(5); count > 0; --count) {
      // The last six pieces are not UTF-8; most strings hold none of them.
      built += pieces[pick(pick(4) == 0 ? pieces.size() : pieces.size() - 6)];
    }
    return built;
  }

  // Now and then nested about as deep as the parser allows.
  [[nodiscard]] std::string payload() {
    const std::size_t depth = pick(8) == 0 ? 250 + pick(8) : pick(4);
    const auto nested = std::string(depth, '[') + "1.50" + std::string(depth, ']');
    switch (pick(6)) {
    case 0:
      return R"( { "b" : 1e2 , "a" : )" + nested + " } ";
    case 1:
      return R"({"x":)" + nested + R"(,"x":"kept"})";
    case 2:
      return nested + "]";
    case 3:
      return "\"" + text() + "\"";
    default:
      return nested;
    }
  }

  [[nodiscard]] std::vector<DocBlock> blocks() {
    std::vector<DocBlock> built{};
    for (std::size_t count = pick(4); count > 0; --count) {
      if (pick(2) == 0) {
        built.emplace_back(DocText{.text = text()});
      } else {
        built.emplace_back(
            DocToolResult{.result = {.text = payload()}, .tool_call_id = text()});
      }
    }
    return built;
  }

private:
  std::minstd_rand random_{20261110};
};

// Counts what the two encoders make of `value`, and fails a success whose text
// the parser does not read.
struct Tally {
  std::size_t accepted{};
  std::size_t refused{};

  template <typename Type> void encode(const Type& value) {
    for (const auto& result :
         {schemacpp::encode(value), schemacpp::encode_verbatim(value)}) {
      if (!result) {
        ++refused;
      } else if (++accepted; !schemacpp::is_valid_json(result->text)) {
        CAPTURE(result->text);
        FAIL_CHECK("an encoder wrote text that the parser does not read");
      }
    }
  }
};

} // namespace

TEST_CASE("whatever the encoders write, the parser reads") {
  // The strings and payloads stand at several depths: in the blocks of a
  // vector, and at the end of a chain of objects.
  Scramble scramble{};
  Tally tally{};
  for (int round = 0; round < 3000; ++round) {
    tally.encode(scramble.blocks());
    tally.encode(noted_chain(1 + scramble.pick(6), scramble.payload()));
  }
  // Both outcomes are common, so the loop tests what it means to.
  CHECK(tally.accepted > 2000);
  CHECK(tally.refused > 2000);
}

TEST_CASE("unknown member issues retain decoded keys and point to the owning object") {
  struct Renamed {
    [[= schemacpp::name{"token"}]] int id{};
  };
  struct Record {
    [[= schemacpp::flatten]] Renamed joined;
  };
  struct Request {
    [[= schemacpp::name{"a/b~c"}]] std::vector<Record> rows;
  };
  const auto error = [] {
    auto view = schemacpp::JsonView::parse(
        R"({"a/b~c":[{},{"":0,"id":1,"a\u0000.\"/~星":2,"token":"bad"}]})");
    REQUIRE(view);
    auto failed = schemacpp::decode<Request>(*view);
    REQUIRE_FALSE(failed);
    return failed.error();
  }();
  REQUIRE(error.issues.size() == 4);
  CHECK(error.issues[0].unknown_key == "");
  CHECK(error.issues[1].unknown_key == std::string{"a\0.\"/~星", 9});
  CHECK(error.issues[2].unknown_key == "id");
  for (const auto& issue : error.issues) {
    if (issue.kind == schemacpp::IssueKind::unknown_member) {
      REQUIRE(issue.unknown_key.has_value());
      CHECK(schemacpp::json_pointer(issue.path) == "/a~1b~0c/1");
      CHECK(issue.reason == "contains unknown member " +
                                schemacpp::escape_json_string(*issue.unknown_key));
    } else {
      CHECK_FALSE(issue.unknown_key);
      CHECK(schemacpp::json_pointer(issue.path) == "/a~1b~0c/1/token");
    }
  }
}

namespace protocol_literals {
using schemacpp::literal;
using Version = literal<"2.0">;
using Revision = literal<2>;
using Enabled = literal<true>;

struct Request {
  Version jsonrpc;
  Revision revision{};
  Enabled enabled{};
};

static_assert(Version::value == "2.0" && Revision::value == 2 && Enabled::value);
static_assert(schemacpp::schema_v<Version> == R"({"const":"2.0","type":"string"})");
static_assert(schemacpp::schema_v<Revision> == R"({"const":2,"type":"integer"})");
static_assert(schemacpp::schema_v<Enabled> == R"({"const":true,"type":"boolean"})");
static_assert(
    schemacpp::schema_v<Request> ==
    R"({"additionalProperties":false,"properties":{"enabled":{"const":true,"default":true,"type":"boolean"},"jsonrpc":{"const":"2.0","type":"string"},"revision":{"const":2,"default":2,"type":"integer"}},"required":["jsonrpc"],"type":"object"})");
static_assert(!schemacpp::SupportedValue<std::variant<Version, std::string>>);

[[= schemacpp::tool{"Check the request"}]] inline Enabled check(Request) { return {}; }
} // namespace protocol_literals

TEST_CASE("literals round trip at roots, variants, patches and tools") {
  using namespace protocol_literals;
  const auto check_rt = []<typename T>(const std::string_view expected) {
    CHECK(schemacpp::encode(T{})->text == expected);
    CHECK(schemacpp::decode<T>(expected));
    CHECK(schemacpp::validate(T{}));
  };
  check_rt.template operator()<Version>(R"("2.0")");
  check_rt.template operator()<Revision>("2");
  check_rt.template operator()<Enabled>("true");
  check_rt.template operator()<literal<false>>("false");
  check_rt.template operator()<literal<"">>(R"("")");
  check_rt.template operator()<literal<"a\n\"b">>(R"("a\n\"b")");
  check_rt.template operator()<literal<std::numeric_limits<std::int64_t>::min()>>(
      "-9223372036854775808");
  check_rt.template operator()<literal<std::numeric_limits<std::uint64_t>::max()>>(
      "18446744073709551615");
  CHECK_FALSE(schemacpp::decode<Revision>("3"));
  CHECK_FALSE(schemacpp::decode<Enabled>("false"));
  CHECK_FALSE(schemacpp::decode<Enabled>("1"));
  CHECK_FALSE(schemacpp::decode<Version>("2"));

  using Choice = std::variant<Enabled, Revision, Version>;
  CHECK(schemacpp::decode<Choice>(R"("2.0")"));
  CHECK(schemacpp::decode<Choice>("2"));
  CHECK(schemacpp::decode<Choice>("true"));
  CHECK_FALSE(schemacpp::decode<Choice>("1"));

  const auto tools = schemacpp::bind<^^protocol_literals::check>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text == schemacpp::schema_v<Request>);
  CHECK(tools[0].output_schema->text == schemacpp::schema_v<Enabled>);
  CHECK(tools[0].invoke(R"({"jsonrpc":"2.0"})")->text == "true");
  const auto rejected = tools[0].invoke(R"({"jsonrpc":"1.0"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == R"($.jsonrpc must equal "2.0")");
  CHECK(rejected.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
  CHECK_FALSE(schemacpp::decode<schemacpp::patch_t<Request>>(R"({"revision":3})"));
  CHECK(schemacpp::decode<schemacpp::patch_t<Request>>(R"({"revision":2})"));
}

TEST_CASE("a literal reports a wrong type or a different constant consistently") {
  using namespace protocol_literals;
  const auto expect = [](const auto& decoded, const schemacpp::IssueKind kind,
                         const std::string_view message) {
    REQUIRE_FALSE(decoded);
    REQUIRE(decoded.error().issues.size() == 1);
    CHECK(decoded.error().issues[0].kind == kind);
    CHECK(decoded.error().message == message);
  };
  using enum schemacpp::IssueKind;
  expect(schemacpp::decode<Version>("2"), wrong_type, "$ must be a string");
  expect(schemacpp::decode<Version>(R"("1.0")"), violated_constraint,
         R"($ must equal "2.0")");
  expect(schemacpp::decode<Revision>(R"("2")"), wrong_type, "$ must be an integer");
  expect(schemacpp::decode<Revision>("2.5"), wrong_type, "$ must be an integer");
  expect(schemacpp::decode<Revision>("3"), violated_constraint, "$ must equal 2");
  expect(schemacpp::decode<Enabled>("1"), wrong_type, "$ must be a boolean");
  expect(schemacpp::decode<Enabled>("false"), violated_constraint, "$ must equal true");

  // The C++ width of the constant never shows through as a range limit.
  using Short = literal<std::int16_t{2}>;
  expect(schemacpp::decode<Short>("70000"), violated_constraint, "$ must equal 2");
  expect(schemacpp::decode<Revision>("5000000000"), violated_constraint,
         "$ must equal 2");
  expect(schemacpp::decode<Revision>("-18446744073709551615"), wrong_type,
         "$ must be an integer");
  expect(schemacpp::decode<literal<std::numeric_limits<std::uint64_t>::max()>>("-1"),
         violated_constraint, "$ must equal 18446744073709551615");

  constexpr schemacpp::DecodeOptions coerce{.coerce_scalars = true};
  CHECK(schemacpp::decode<Revision>(R"("2")", coerce));
  CHECK(schemacpp::decode<Short>(R"("2")", coerce));
  expect(schemacpp::decode<Short>(R"("70000")", coerce), violated_constraint,
         "$ must equal 2");
  expect(schemacpp::decode<Short>(R"("x")", coerce), wrong_type,
         "$ must be an integer");
}

TEST_CASE("an integer literal beside a floating alternative falls back on any other "
          "integer") {
  using namespace protocol_literals;
  using Choice = std::variant<Revision, double>;
  static_assert(schemacpp::SupportedValue<Choice>);
  const auto exact = schemacpp::decode<Choice>("2");
  REQUIRE(exact);
  CHECK(std::holds_alternative<Revision>(*exact));
  const auto fraction = schemacpp::decode<Choice>("2.5");
  REQUIRE(fraction);
  CHECK(*exact != *fraction);
  CHECK(std::get<double>(*fraction) == 2.5);
  const auto other = schemacpp::decode<Choice>("3");
  REQUIRE(other);
  CHECK(std::get<double>(*other) == 3.0);
  const auto huge = schemacpp::decode<Choice>("18446744073709551615");
  REQUIRE(huge);
  CHECK(std::holds_alternative<double>(*huge));

  constexpr schemacpp::DecodeOptions coerce{.coerce_scalars = true};
  const auto quoted = schemacpp::decode<Choice>(R"("2")", coerce);
  REQUIRE(quoted);
  CHECK(std::holds_alternative<Revision>(*quoted));
  const auto quoted_other = schemacpp::decode<Choice>(R"("3")", coerce);
  REQUIRE(quoted_other);
  CHECK(std::get<double>(*quoted_other) == 3.0);
  CHECK_FALSE(schemacpp::decode<Choice>(R"("2")"));

  // Without a floating alternative, a different integer is still rejected.
  using Exact = std::variant<Revision, Version>;
  CHECK_FALSE(schemacpp::decode<Exact>("3"));
}

namespace encode_into_cases {
struct Event {
  std::string label;
  schemacpp::Json payload;
};
struct[[ = schemacpp::skip_null, = schemacpp::tag{"event"} ]] SparseEvent {
  std::optional<int> a;
  std::optional<int> z;
};
struct DeepNode {
  std::optional<std::indirect<DeepNode>> next{};
};
} // namespace encode_into_cases

TEST_CASE("encode_pretty indents canonical model and raw JSON output") {
  using encode_into_cases::Event;
  const Event event{.label = "Ada", .payload = {.text = R"({"z":[],"a":1.50})"}};
  const auto pretty = schemacpp::encode_pretty(event);
  REQUIRE(pretty);
  CHECK(pretty->text == "{\n  \"label\": \"Ada\",\n  \"payload\": {\n    \"a\": 1.5,\n "
                        "   \"z\": []\n  }\n}");
  CHECK(schemacpp::compact_json(pretty->text) == schemacpp::encode(event)->text);
  CHECK(schemacpp::encode_pretty(std::vector{1, 2}, 4)->text == "[\n    1,\n    2\n]");
  CHECK(schemacpp::encode_pretty(Event{.label = "", .payload = {.text = "{"}})
            .error()
            .message == "$.payload is not valid JSON");
}

TEST_CASE("encode_into preserves spellings, tag placement and error rollback") {
  using namespace encode_into_cases;
  const Event event{.label = "Ada", .payload = {.text = R"({"z":[],"a":1.50})"}};

  std::string buffer{"["};
  buffer.reserve(256);
  const auto capacity = buffer.capacity();
  REQUIRE(schemacpp::encode_into(event, buffer));
  buffer += ',';
  REQUIRE(schemacpp::encode_verbatim_into(event, buffer));
  buffer += ']';
  CHECK(buffer == "[" + schemacpp::encode(event)->text + "," +
                      schemacpp::encode_verbatim(event)->text + "]");
  buffer.clear();
  REQUIRE(schemacpp::encode_into(event, buffer));
  CHECK(buffer == schemacpp::encode(event)->text);
  CHECK(buffer.capacity() == capacity);

  struct SparseCase {
    SparseEvent value;
    std::string_view plain;
    std::string_view tagged;
  };
  for (const auto& [sparse, plain, tagged] : {
           SparseCase{{}, "{}", R"({"type":"event"})"},
           SparseCase{{1, {}}, R"({"a":1})", R"({"a":1,"type":"event"})"},
           SparseCase{{{}, 2}, R"({"z":2})", R"({"type":"event","z":2})"},
           SparseCase{{1, 2}, R"({"a":1,"z":2})", R"({"a":1,"type":"event","z":2})"},
       }) {
    buffer.clear();
    REQUIRE(schemacpp::encode_into(sparse, buffer));
    CHECK(buffer == plain);
    buffer.clear();
    REQUIRE(schemacpp::encode_into(std::variant<SparseEvent>{sparse}, buffer));
    CHECK(buffer == tagged);
  }

  const auto check_rollback = [](const auto& value, const std::string_view message) {
    for (const bool verbatim : {false, true}) {
      std::string out{"prefix"};
      const auto status = verbatim ? schemacpp::encode_verbatim_into(value, out)
                                   : schemacpp::encode_into(value, out);
      REQUIRE_FALSE(status);
      CHECK(out == "prefix");
      CHECK(status.error().message == message);
      CHECK(status.error().model_message.empty());
    }
  };
  check_rollback(
      std::map<std::string, std::vector<double>>{
          {"scores", {1, 2, std::numeric_limits<double>::quiet_NaN()}}},
      "$.scores[2] must be finite");
  check_rollback(
      std::vector<std::string>{std::string(128, 'a'), "\xff"},
      "the value holds a string that is not valid UTF-8, so it cannot be JSON");
  check_rollback(Event{.label = "e", .payload = {.text = "[42"}},
                 "$.payload is not valid JSON");
  const auto depth = schemacpp::max_json_depth;
  check_rollback(
      Event{.label = "e",
            .payload = {.text = std::string(depth, '[') + std::string(depth, ']')}},
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON");
  DeepNode tree{};
  std::string path{"$"};
  for (std::size_t i = 0; i < depth; ++i) {
    tree = DeepNode{.next = std::indirect{std::move(tree)}};
    path += ".next";
  }
  check_rollback(tree, path + " is an array or object nested more than 256 deep, so "
                              "the value cannot be JSON");
}

TEST_CASE("encode_into handles aliased strings, views and raw JSON buffers") {
  using encode_into_cases::Event;
  std::string self{"short"};
  REQUIRE(schemacpp::encode_into(self, self));
  CHECK(self == R"(short"short")");
  Event aliased{.label = std::string(100, 'x'), .payload = {.text = "[ 1 ]"}};
  const auto expected_alias =
      aliased.payload.text + schemacpp::encode_verbatim(aliased)->text;
  REQUIRE(schemacpp::encode_verbatim_into(aliased, aliased.payload.text));
  CHECK(aliased.payload.text == expected_alias);
  struct Borrowed {
    std::string first;
    std::vector<std::optional<std::string_view>> last;
  };
  std::string buf(64, 'a');
  const Borrowed borrowed{.first = std::string(128, 'x'),
                          .last = {std::string_view{buf}.substr(3, 42)}};
  const auto appended = buf + schemacpp::encode(borrowed)->text;
  REQUIRE(schemacpp::encode_into(borrowed, buf));
  CHECK(buf == appended);
  struct[[= schemacpp::transparent]] Label {
    std::string_view text;
  };
  std::string name{"Ada"};
  REQUIRE(schemacpp::encode_into(std::map<std::string, Label>{{"label", Label{name}}},
                                 name));
  CHECK(name == R"(Ada{"label":"Ada"})");
  // A flat map's key storage survives the move, so a caller can still hold
  // the destination as a reference to one of its keys.
  for (const auto verbatim : {false, true}) {
    std::vector<std::string> keys{"x"};
    auto& key = keys.front();
    std::flat_map<std::string, int> keyed(std::sorted_unique, std::move(keys),
                                          std::vector<int>{1});
    REQUIRE(std::addressof(keyed.keys().front()) == std::addressof(key));
    const auto separate = verbatim ? schemacpp::encode_verbatim(keyed)->text
                                   : schemacpp::encode(keyed)->text;
    const auto prefixed = key + separate;
    const auto status = verbatim ? schemacpp::encode_verbatim_into(keyed, key)
                                 : schemacpp::encode_into(keyed, key);
    REQUIRE(status);
    CHECK(key == prefixed);
    CHECK(key == R"(x{"x":1})");
  }
  schemacpp::Json bad_alias{.text = "[1"};
  const auto bad_status = schemacpp::encode_into(bad_alias, bad_alias.text);
  REQUIRE_FALSE(bad_status);
  CHECK(bad_alias.text == "[1");
  CHECK(bad_status.error().message == "$ is not valid JSON");
}

namespace canonical_decode_cases {

using schemacpp::Json;
using schemacpp::Status;

struct RawEnvelope {
  std::string label;
  int count{};
  double ratio{};
  Json body;
  Json defaulted{.text = R"({ "keep" : 1 })"};
};

struct NestedHolder {
  std::vector<Json> items;
  std::map<std::string, Json> table;
  std::optional<Json> maybe;
  std::array<Json, 2> fixed;
  std::tuple<int, Json> pair;
  [[= schemacpp::extra]] std::map<std::string, Json> extra;
};

struct[[= schemacpp::tag{"event"}]] EventPayload {
  Json data;
};

struct[[= schemacpp::tag{"ping"}]] PingPayload {
  int seq{};
};

using MixedVariant =
    std::variant<std::string, EventPayload, PingPayload, std::vector<Json>>;

struct[[= schemacpp::transparent]] TransparentJson {
  Json value;
};

class AdaptedJson {
public:
  explicit AdaptedJson(std::string text) : text_(std::move(text)) {}
  [[nodiscard]] const std::string& text() const noexcept { return text_; }

private:
  std::string text_;
};

inline Status reject_spaces(Json& value) {
  if (value.text.contains(' ')) {
    return schemacpp::fail("must not contain spaces");
  }
  return {};
}

inline Status require_a_first(const Json& value) {
  if (!value.text.starts_with(R"({"a":)")) {
    return schemacpp::fail("must begin with key a");
  }
  return {};
}

struct CheckedJson {
  [[
    = schemacpp::normalize<&reject_spaces>, = schemacpp::check<&require_a_first>,
    = schemacpp::default_on_error
  ]] Json body{.text = R"({ "fallback" : 1 })"};
};

struct CoercedInner {
  Json body;
};

struct CoercedOuter {
  [[= schemacpp::default_on_error]] CoercedInner inner{};
};

template <typename Type>
[[nodiscard]] schemacpp::Result<Type>
decode_both(const std::string_view text, const schemacpp::DecodeOptions& options,
            const bool from_view) {
  if (!from_view) {
    return schemacpp::decode<Type>(text, options);
  }
  const auto view = schemacpp::JsonView::parse(text);
  REQUIRE(view);
  return schemacpp::decode<Type>(*view, options);
}

} // namespace canonical_decode_cases

template <> struct schemacpp::adapter<canonical_decode_cases::AdaptedJson> {
  using wire_type = schemacpp::Json;

  static schemacpp::Result<canonical_decode_cases::AdaptedJson> from_wire(Json wire) {
    return canonical_decode_cases::AdaptedJson{std::move(wire.text)};
  }

  static schemacpp::Result<Json>
  to_wire(const canonical_decode_cases::AdaptedJson& value) {
    return Json{.text = value.text()};
  }
};

TEST_CASE("canonicalize_json matches JsonView::to_json without affecting defaults or "
          "typed fields") {
  using canonical_decode_cases::decode_both;
  using canonical_decode_cases::RawEnvelope;
  constexpr schemacpp::DecodeOptions canonical_opts{.canonicalize_json = true};

  constexpr std::string_view raw =
      R"({"z": [1, -42, 18446744073709551615, 2.50, 1e2, -0, )"
      R"(123456789012345678901234567890, 0.10000000000000000001], )"
      R"("s": "\u0041\/\n", "dup": 1, "\u0064up": 2, "a": null})";
  const auto parsed_raw = schemacpp::JsonView::parse(raw);
  REQUIRE(parsed_raw);
  const std::string expected = parsed_raw->to_json().text;
  CHECK(expected == R"({"a":null,"dup":2,"s":"A/\n","z":[1,-42,18446744073709551615,)"
                    R"(2.5,100,-0,1.2345678901234568E29,0.1]})");

  const std::string envelope_text =
      R"({"label":"a\u0042","count":7,"ratio":2.50,"body":  )" + std::string{raw} +
      "  }";

  for (const bool from_view : {false, true}) {
    const auto root_default = decode_both<schemacpp::Json>(raw, {}, from_view);
    const auto root_canon =
        decode_both<schemacpp::Json>(raw, canonical_opts, from_view);
    REQUIRE(root_default);
    REQUIRE(root_canon);
    CHECK(root_default->text == raw);
    CHECK(root_canon->text == expected);

    const auto env_default = decode_both<RawEnvelope>(envelope_text, {}, from_view);
    const auto env_canon =
        decode_both<RawEnvelope>(envelope_text, canonical_opts, from_view);
    REQUIRE(env_default);
    REQUIRE(env_canon);
    CHECK(env_default->body.text == raw);
    CHECK(env_canon->body.text == expected);
    // Unrelated typed fields and omitted default initializers are unaffected.
    CHECK(env_canon->label == env_default->label);
    CHECK(env_canon->count == env_default->count);
    CHECK(env_canon->ratio == env_default->ratio);
    CHECK(env_canon->defaulted.text == R"({ "keep" : 1 })");
  }
  const auto null_view =
      schemacpp::decode<schemacpp::Json>(schemacpp::JsonView{}, canonical_opts);
  REQUIRE(null_view);
  CHECK(null_view->text == "null");
}

TEST_CASE("canonicalize_json covers nested containers, optionals, variants, extra, "
          "wrappers, and adapters") {
  using namespace canonical_decode_cases;
  constexpr schemacpp::DecodeOptions canonical_opts{.canonicalize_json = true};

  const std::string nested_text = R"({"items":[{"b":1,"a":2},[ 1 , 2.0 ]],)"
                                  R"("table":{"k":{ "y" : "\u0041" , "x" : 1e2 }},)"
                                  R"("maybe":{ "z" : true , "a" : false },)"
                                  R"("fixed":[{ "b" : 2 , "a" : 1 }, 3.50],)"
                                  R"("pair":[9, { "d" : 4 , "c" : 3 }],)"
                                  R"("ext":{ "q" : 1.00 , "p" : 2 }})";

  for (const bool from_view : {false, true}) {
    const auto holder =
        decode_both<NestedHolder>(nested_text, canonical_opts, from_view);
    REQUIRE(holder);
    REQUIRE(holder->items.size() == 2);
    CHECK(holder->items[0].text == R"({"a":2,"b":1})");
    CHECK(holder->items[1].text == "[1,2]");
    CHECK(holder->table.at("k").text == R"({"x":100,"y":"A"})");
    REQUIRE(holder->maybe);
    CHECK(holder->maybe->text == R"({"a":false,"z":true})");
    CHECK(holder->fixed[0].text == R"({"a":1,"b":2})");
    CHECK(holder->fixed[1].text == "3.5");
    CHECK(std::get<1>(holder->pair).text == R"({"c":3,"d":4})");
    CHECK(holder->extra.at("ext").text == R"({"p":2,"q":1})");

    const auto empty_opt =
        decode_both<std::optional<Json>>("null", canonical_opts, from_view);
    REQUIRE(empty_opt);
    CHECK_FALSE(empty_opt->has_value());

    const auto ev = decode_both<MixedVariant>(
        R"({"type":"event","data":{ "b" : 1 , "a" : 2 }})", canonical_opts, from_view);
    REQUIRE(ev);
    CHECK(std::get<EventPayload>(*ev).data.text == R"({"a":2,"b":1})");

    const auto list = decode_both<MixedVariant>(R"([{ "z" : 1 , "a" : 2 }])",
                                                canonical_opts, from_view);
    REQUIRE(list);
    CHECK(std::get<std::vector<Json>>(*list)[0].text == R"({"a":2,"z":1})");

    const auto wrapped = decode_both<TransparentJson>(R"({ "b" : 1 , "a" : 2 })",
                                                      canonical_opts, from_view);
    REQUIRE(wrapped);
    CHECK(wrapped->value.text == R"({"a":2,"b":1})");

    const auto adapted =
        decode_both<AdaptedJson>(R"({ "b" : 1 , "a" : 2 })", canonical_opts, from_view);
    REQUIRE(adapted);
    CHECK(adapted->text() == R"({"a":2,"b":1})");
  }
}

TEST_CASE("canonicalize_json runs before member checks and works with coerced "
          "structures") {
  using namespace canonical_decode_cases;
  constexpr schemacpp::DecodeOptions canonical_opts{.canonicalize_json = true};

  // Without canonicalization, spaces trigger the normalizer failure and fallback.
  const auto uncanonical =
      schemacpp::decode<CheckedJson>(R"({"body": { "b" : 1 , "a" : 2 }})");
  REQUIRE(uncanonical);
  CHECK(uncanonical->body.text == R"({ "fallback" : 1 })");

  // With canonicalization, both normalizer and check see canonical text.
  const auto canonical = schemacpp::decode<CheckedJson>(
      R"({"body": { "b" : 1 , "a" : 2 }})", canonical_opts);
  REQUIRE(canonical);
  CHECK(canonical->body.text == R"({"a":2,"b":1})");

  // Check rejection still falls back to the member initializer.
  const auto rejected =
      schemacpp::decode<CheckedJson>(R"({"body": { "z" : 1 }})", canonical_opts);
  REQUIRE(rejected);
  CHECK(rejected->body.text == R"({ "fallback" : 1 })");

  // Coerced structures canonicalize embedded Json when enabled and keep source
  // otherwise.
  constexpr std::string_view coerced_input =
      R"({"inner":"{\"body\": { \"z\" : 1.00 , \"a\" : \"\\u0041\" }}"})";
  const auto coerced_raw =
      schemacpp::decode<CoercedOuter>(coerced_input, {.coerce_structures = true});
  REQUIRE(coerced_raw);
  CHECK(coerced_raw->inner.body.text == R"({ "z" : 1.00 , "a" : "\u0041" })");

  const auto coerced_canon = schemacpp::decode<CoercedOuter>(
      coerced_input, {.coerce_structures = true, .canonicalize_json = true});
  REQUIRE(coerced_canon);
  CHECK(coerced_canon->inner.body.text == R"({"a":"A","z":1})");
}

TEST_CASE("canonicalize_json honors reject_duplicate_keys before canonicalizing") {
  using namespace canonical_decode_cases;
  constexpr schemacpp::DecodeOptions unique_canon{.reject_duplicate_keys = true,
                                                  .canonicalize_json = true};
  constexpr schemacpp::DecodeOptions last_wins_canon{.canonicalize_json = true};
  constexpr std::string_view dup_input = R"({"body":{"a":1,"\u0061":2,"b":3}})";

  for (const bool from_view : {false, true}) {
    const auto rejected = decode_both<Payload>(dup_input, unique_canon, from_view);
    REQUIRE_FALSE(rejected);
    REQUIRE(rejected.error().issues.size() == 1);
    CHECK(rejected.error().issues[0].kind == schemacpp::IssueKind::invalid_json);

    const auto accepted = decode_both<Payload>(dup_input, last_wins_canon, from_view);
    REQUIRE(accepted);
    CHECK(accepted->body.text == R"({"a":2,"b":3})");
  }

  constexpr std::string_view dup_coerced =
      R"({"inner":"{\"body\":{\"z\":1,\"a\":2,\"\\u0061\":3}}"})";
  const auto coerced_rejected =
      schemacpp::decode<CoercedOuter>(dup_coerced, {.coerce_structures = true,
                                                    .reject_duplicate_keys = true,
                                                    .canonicalize_json = true});
  REQUIRE_FALSE(coerced_rejected);
  REQUIRE(coerced_rejected.error().issues.size() == 1);
  CHECK(coerced_rejected.error().issues[0].kind == schemacpp::IssueKind::invalid_json);

  const auto coerced_accepted = schemacpp::decode<CoercedOuter>(
      dup_coerced, {.coerce_structures = true, .canonicalize_json = true});
  REQUIRE(coerced_accepted);
  CHECK(coerced_accepted->inner.body.text == R"({"a":3,"z":1})");
}

namespace encode_options_cases {

struct Sample {
  double value{};
  schemacpp::Json payload;
};

struct[[= schemacpp::transparent]] Rate {
  double value{};
};

class ScaledDouble {
public:
  explicit ScaledDouble(const double value = 0.0) : value_{value} {}
  [[nodiscard]] double value() const noexcept { return value_; }

private:
  double value_{};
};

struct SetEntry {
  double value{};
  schemacpp::Json note;
  bool operator<(const SetEntry& other) const {
    return std::tie(value, note.text) < std::tie(other.value, other.note.text);
  }
};

struct RichEnvelope {
  double neg_zero{};
  float small_float{};
  std::vector<double> values;
  std::map<std::string, double> metrics;
  std::variant<double, std::string> choice;
  std::optional<double> maybe;
  std::set<double> scalar_set;
  std::set<SetEntry> object_set;
  Rate rate{};
  ScaledDouble scaled{};
  schemacpp::Json payload;
  [[= schemacpp::extra]] std::map<std::string, schemacpp::Json> extras;
};

} // namespace encode_options_cases

template <> struct schemacpp::adapter<encode_options_cases::ScaledDouble> {
  using wire_type = double;
  static schemacpp::Result<encode_options_cases::ScaledDouble>
  from_wire(const double value) {
    return encode_options_cases::ScaledDouble{value};
  }
  static schemacpp::Result<double>
  to_wire(const encode_options_cases::ScaledDouble& value) {
    return value.value();
  }
};

TEST_CASE("EncodeOptions selects number and embedded Json spellings independently") {
  using encode_options_cases::Sample;
  using schemacpp::EncodeOptions;
  using schemacpp::JsonSpelling;
  using schemacpp::NumberSpelling;

  constexpr EncodeOptions defaults{};
  static_assert(defaults.numbers == NumberSpelling::canonical);
  static_assert(defaults.json == JsonSpelling::canonical);

  const Sample sample{
      .value = 1e-7,
      .payload = {.text = R"({ "z" : 12345678901234567890123 , "a" : 1.50 })"},
  };
  constexpr std::string_view canonical_json = R"({"a":1.5,"z":1.2345678901234568E22})";
  constexpr std::string_view verbatim_json =
      R"({ "z" : 12345678901234567890123 , "a" : 1.50 })";

  struct Expectation {
    EncodeOptions options;
    std::string expected;
  };
  const std::array cases{
      Expectation{{NumberSpelling::canonical, JsonSpelling::canonical},
                  std::string{R"({"payload":)"} + std::string{canonical_json} +
                      R"(,"value":1E-7})"},
      Expectation{{NumberSpelling::canonical, JsonSpelling::verbatim},
                  std::string{R"({"payload":)"} + std::string{verbatim_json} +
                      R"(,"value":1E-7})"},
      Expectation{{NumberSpelling::shortest, JsonSpelling::canonical},
                  std::string{R"({"payload":)"} + std::string{canonical_json} +
                      R"(,"value":1e-07})"},
      Expectation{{NumberSpelling::shortest, JsonSpelling::verbatim},
                  std::string{R"({"payload":)"} + std::string{verbatim_json} +
                      R"(,"value":1e-07})"},
  };

  for (const auto& [options, expected] : cases) {
    const auto encoded = schemacpp::encode(sample, options);
    REQUIRE(encoded);
    CHECK(encoded->text == expected);

    std::string buffer{"["};
    REQUIRE(schemacpp::encode_into(sample, buffer, options));
    CHECK(buffer == "[" + expected);
  }

  // Existing v0.9.0 entry points preserve their exact defaults.
  CHECK(schemacpp::encode(sample)->text == cases[0].expected);
  CHECK(schemacpp::encode_verbatim(sample)->text == cases[3].expected);
  std::string out{};
  REQUIRE(schemacpp::encode_into(sample, out));
  CHECK(out == cases[0].expected);
  out.clear();
  REQUIRE(schemacpp::encode_verbatim_into(sample, out));
  CHECK(out == cases[3].expected);
}

TEST_CASE("EncodeOptions canonical numbers match encode() across boundaries and "
          "nested types") {
  using namespace encode_options_cases;
  using schemacpp::EncodeOptions;
  using schemacpp::JsonSpelling;
  using schemacpp::NumberSpelling;

  constexpr EncodeOptions canonical_typed{.numbers = NumberSpelling::canonical,
                                          .json = JsonSpelling::verbatim};
  constexpr EncodeOptions shortest_canonical_json{.numbers = NumberSpelling::shortest,
                                                  .json = JsonSpelling::canonical};

  for (const double value : {1e-7, 1e16, 1e-5, 0.0001, -0.0, 0.0, 0x1p53, 1e20,
                             std::numeric_limits<double>::max(),
                             std::numeric_limits<double>::denorm_min()}) {
    CHECK(schemacpp::encode(value, canonical_typed)->text ==
          schemacpp::encode(value)->text);
    CHECK(schemacpp::encode(value, shortest_canonical_json)->text ==
          schemacpp::encode_verbatim(value)->text);
  }
  for (const float value : {1e-7f, 1e16f, 1e-5f, 0.0001f, -0.0f, 0x1p24f,
                            std::numeric_limits<float>::max()}) {
    CHECK(schemacpp::encode(value, canonical_typed)->text ==
          schemacpp::encode(value)->text);
    CHECK(schemacpp::encode(value, shortest_canonical_json)->text ==
          schemacpp::encode_verbatim(value)->text);
  }

  const RichEnvelope envelope{
      .neg_zero = -0.0,
      .small_float = 1e-7f,
      .values = {1e-7, 1e16, 1e-5, 0.0001, 0x1p53, 1e20},
      .metrics = {{"big", std::numeric_limits<double>::max()}, {"tiny", 1e-7}},
      .choice = 1e-5,
      .maybe = 1e16,
      .scalar_set = {-0.0, 1e-7, 1e16},
      .object_set = {SetEntry{.value = 1e-7, .note = {.text = R"({ "k" : 1.00 })"}}},
      .rate = Rate{1e-7},
      .scaled = ScaledDouble{1e16},
      .payload = {.text = R"({ "b" : 2.50 , "a" : 12345678901234567890123 })"},
      .extras = {{"z_raw", schemacpp::Json{.text = R"([ 1.0 , 2.00 ])"}}},
  };
  const auto encoded = schemacpp::encode(envelope, canonical_typed);
  REQUIRE(encoded);
  const std::string expected =
      R"({"choice":1E-5,"maybe":1E16,"metrics":{"big":)" +
      schemacpp::encode(std::numeric_limits<double>::max())->text +
      R"(,"tiny":1E-7},"neg_zero":-0,"object_set":[{"note":{ "k" : 1.00 },"value":1E-7}],)"
      R"("payload":{ "b" : 2.50 , "a" : 12345678901234567890123 },"rate":1E-7,)"
      R"("scalar_set":[-0,1E-7,1E16],"scaled":1E16,"small_float":)" +
      schemacpp::encode(1e-7f)->text +
      R"(,"values":[1E-7,1E16,1E-5,0.0001,9007199254740992,1E20],"z_raw":[ 1.0 , 2.00 ]})";
  CHECK(encoded->text == expected);

  // Set deduplication follows the chosen JsonSpelling while keeping canonical floats.
  const std::set<SetEntry> equivalent_json{
      SetEntry{.value = 1e-7, .note = {.text = R"({ "a" : 1 })"}},
      SetEntry{.value = 1e-7, .note = {.text = R"({"a":1})"}},
  };
  CHECK_FALSE(schemacpp::encode(equivalent_json));
  const auto kept = schemacpp::encode(equivalent_json, canonical_typed);
  REQUIRE(kept);
  CHECK(kept->text ==
        R"([{"note":{ "a" : 1 },"value":1E-7},{"note":{"a":1},"value":1E-7}])");
}

TEST_CASE("EncodeOptions rejects invalid Json, excessive depth, and non-finite "
          "numbers with rollback") {
  using encode_options_cases::Sample;
  using schemacpp::EncodeOptions;
  using schemacpp::JsonSpelling;
  using schemacpp::NumberSpelling;

  const std::array all_options{
      EncodeOptions{NumberSpelling::canonical, JsonSpelling::canonical},
      EncodeOptions{NumberSpelling::canonical, JsonSpelling::verbatim},
      EncodeOptions{NumberSpelling::shortest, JsonSpelling::canonical},
      EncodeOptions{NumberSpelling::shortest, JsonSpelling::verbatim},
  };
  const auto check_failure = [&](const auto& value, const std::string_view message) {
    for (const auto options : all_options) {
      const auto result = schemacpp::encode(value, options);
      REQUIRE_FALSE(result);
      CHECK(result.error().message == message);
      CHECK(result.error().model_message.empty());

      std::string out{"prefix"};
      const auto status = schemacpp::encode_into(value, out, options);
      REQUIRE_FALSE(status);
      CHECK(out == "prefix");
      CHECK(status.error().message == message);
    }
  };

  check_failure(Sample{.value = 1e-7, .payload = {.text = "{"}},
                "$.payload is not valid JSON");
  const auto depth = schemacpp::max_json_depth;
  check_failure(
      Sample{.value = 1e-7,
             .payload = {.text = std::string(depth, '[') + std::string(depth, ']')}},
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON");
  check_failure(Sample{.value = std::numeric_limits<double>::quiet_NaN(),
                       .payload = {.text = "1"}},
                "$.value must be finite");
  check_failure(Sample{.value = std::numeric_limits<double>::infinity(),
                       .payload = {.text = "1"}},
                "$.value must be finite");
  check_failure(Sample{.value = -std::numeric_limits<double>::infinity(),
                       .payload = {.text = "1"}},
                "$.value must be finite");
  check_failure(std::numeric_limits<float>::quiet_NaN(), "$ must be finite");
}

TEST_CASE("encode_into with EncodeOptions handles aliased output buffers safely") {
  using encode_options_cases::Sample;
  using schemacpp::EncodeOptions;
  using schemacpp::JsonSpelling;
  using schemacpp::NumberSpelling;

  for (const auto options :
       {EncodeOptions{NumberSpelling::canonical, JsonSpelling::verbatim},
        EncodeOptions{NumberSpelling::shortest, JsonSpelling::canonical}}) {
    Sample aliased{.value = 1e-7, .payload = {.text = R"({ "z" : 1.50 })"}};
    const auto expected =
        aliased.payload.text + schemacpp::encode(aliased, options)->text;
    REQUIRE(schemacpp::encode_into(aliased, aliased.payload.text, options));
    CHECK(aliased.payload.text == expected);
  }

  constexpr EncodeOptions canonical_typed{.numbers = NumberSpelling::canonical,
                                          .json = JsonSpelling::verbatim};
  Sample bad_json{.value = 1e-7, .payload = {.text = "[1"}};
  const auto bad_json_status =
      schemacpp::encode_into(bad_json, bad_json.payload.text, canonical_typed);
  REQUIRE_FALSE(bad_json_status);
  CHECK(bad_json.payload.text == "[1");
  CHECK(bad_json_status.error().message == "$.payload is not valid JSON");

  Sample bad_num{.value = std::numeric_limits<double>::quiet_NaN(),
                 .payload = {.text = R"({ "ok" : true })"}};
  const auto bad_num_status =
      schemacpp::encode_into(bad_num, bad_num.payload.text, canonical_typed);
  REQUIRE_FALSE(bad_num_status);
  CHECK(bad_num.payload.text == R"({ "ok" : true })");
  CHECK(bad_num_status.error().message == "$.value must be finite");
}

TEST_CASE("decode accepts borrowed JsonRef values from JsonView traversal") {
  struct RefItem {
    std::string name{};
    [[= schemacpp::default_on_error]] int count{7};
  };

  const auto doc = schemacpp::JsonView::parse(
      R"({"items":[{"count":3,"name":"alpha"},{"count":"4","name":"beta"}],"nested":{"count":"bad","name":"gamma"},"scalar":42})");
  REQUIRE(doc);

  const auto items_view = doc->find("items");
  REQUIRE(items_view);
  std::vector<RefItem> decoded_items{};
  for (const schemacpp::JsonRef elem : items_view->elements()) {
    const auto item = schemacpp::decode<RefItem>(
        elem, schemacpp::DecodeOptions{.coerce_scalars = true});
    REQUIRE(item);
    decoded_items.push_back(*item);
  }
  REQUIRE(decoded_items.size() == 2);
  CHECK(decoded_items[0].name == "alpha");
  CHECK(decoded_items[0].count == 3);
  CHECK(decoded_items[1].name == "beta");
  CHECK(decoded_items[1].count == 4);

  bool saw_nested = false;
  for (const auto [key, value] : doc->members()) {
    if (key == "scalar") {
      const auto n = schemacpp::decode<int>(value);
      REQUIRE(n);
      CHECK(*n == 42);
    } else if (key == "nested") {
      saw_nested = true;
      std::size_t recoveries = 0;
      const auto recovered = schemacpp::decode<RefItem>(
          value, {}, [&](const schemacpp::Error&) { ++recoveries; });
      REQUIRE(recovered);
      CHECK(recovered->name == "gamma");
      CHECK(recovered->count == 7);
      CHECK(recoveries == 1);

      const auto child = value.find("name");
      REQUIRE(child);
      const auto wrong = schemacpp::decode<int>(*child);
      REQUIRE_FALSE(wrong);
      CHECK(wrong.error().issues.size() == 1);
      CHECK(wrong.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
      CHECK(wrong.error().message == "$ must be an integer");
    }
  }
  CHECK(saw_nested);

  // Verify JsonRef errors (including duplicate keys) match JsonView and existing
  // overloads remain unambiguous.
  const auto dup_doc = schemacpp::JsonView::parse(R"({"dup":{"name":"a","name":"b"}})");
  REQUIRE(dup_doc);
  for (const auto [key, value] : dup_doc->members()) {
    CHECK(key == "dup");
    const auto dup_err = schemacpp::decode<RefItem>(
        value, schemacpp::DecodeOptions{.reject_duplicate_keys = true});
    const auto view_err = schemacpp::decode<RefItem>(
        *dup_doc->find("dup"), schemacpp::DecodeOptions{.reject_duplicate_keys = true});
    REQUIRE_FALSE(dup_err);
    REQUIRE_FALSE(view_err);
    CHECK(dup_err.error().message == view_err.error().message);
  }
  CHECK(schemacpp::decode<int>("123").value() == 123);
  CHECK(schemacpp::decode<int>(schemacpp::Json{.text = "456"}).value() == 456);
}

namespace streaming_parity {

struct[[= schemacpp::tag{"alpha"}]] Alpha {
  std::string text{};
  int value{};
  [[nodiscard]] bool operator==(const Alpha&) const = default;
};

struct[[= schemacpp::tag{"beta"}]] Beta {
  std::vector<int> nums{};
  schemacpp::Json extra{};
  [[nodiscard]] bool operator==(const Beta& other) const {
    return nums == other.nums && extra.text == other.extra.text;
  }
};

using Tagged = std::variant<Alpha, Beta>;

struct FlattenedMeta {
  [[= schemacpp::alias{"owner_name"}]] std::string owner{};
  [[= schemacpp::length{.min = 2, .max = 8}]] std::string code{};
  [[nodiscard]] bool operator==(const FlattenedMeta&) const = default;
};

struct[[= schemacpp::skip_null]] Model {
  [[= schemacpp::flatten]] FlattenedMeta meta{};
  [[= schemacpp::range{.min = 1, .max = 100}]] int count{1};
  std::optional<std::string> note{"default_note"};
  std::vector<Tagged> items{};
  std::map<std::string, int> scores{};
  std::unordered_map<std::string, int> counts{};
  std::set<std::string> tags{};
  [[nodiscard]] bool operator==(const Model&) const = default;
};

inline int member_check_calls = 0;
inline int class_validator_calls = 0;
inline int normalizer_calls = 0;
inline int adapter_calls = 0;

[[nodiscard]] inline schemacpp::Status check_positive(const int& value) {
  ++member_check_calls;
  if (value > 0) {
    return {};
  }
  return std::unexpected(schemacpp::rejection("must be positive"));
}

inline void normalize_text(std::string& value) {
  ++normalizer_calls;
  if (!value.empty() && value[0] == ' ') {
    value.erase(value.begin());
  }
}

struct CheckedCallbacks {
  [[
    = schemacpp::range{.min = -10, .max = 100}, = schemacpp::check<&check_positive>
  ]] int x{};
  [[= schemacpp::length{.min = 1, .max = 16}]] std::string label{};

  [[= schemacpp::validator]] schemacpp::Status check_class() const {
    ++class_validator_calls;
    if (label != "forbidden") {
      return {};
    }
    return std::unexpected(schemacpp::rejection("forbidden label"));
  }
};

struct NormalizedCallbacks {
  [[= schemacpp::normalize<&normalize_text>]] std::string text{};
  int count{};
};

class AdaptedCode {
public:
  AdaptedCode() = default;
  explicit AdaptedCode(const int raw) : raw_{raw} {}
  [[nodiscard]] int raw() const noexcept { return raw_; }

private:
  int raw_{};
};

struct AdaptedHolder {
  AdaptedCode code{};
  int other{};
};

struct[[= schemacpp::transparent]] Port {
  [[= schemacpp::range{.min = 1}]] std::uint16_t value{};
};

[[nodiscard]] inline schemacpp::Status check_non_bad(const std::string& text) {
  if (text != "bad") {
    return {};
  }
  return std::unexpected(schemacpp::rejection("rejected value"));
}

struct AliasedValidated {
  [[ = schemacpp::alias{"owner_name"},
     = schemacpp::check<&check_non_bad> ]] std::string owner{};
};

struct RecursiveSetNode {
  std::set<RecursiveSetNode> children{};
  [[= schemacpp::check<&check_positive>]] int x{1};
  [[nodiscard]] bool operator<(const RecursiveSetNode& other) const {
    return x < other.x || (x == other.x && children < other.children);
  }
};

struct[[ = schemacpp::tag{"plain"}, = schemacpp::default_tag ]] DefaultPlain {
  std::string label{"empty"};
  int count{0};
  [[nodiscard]] bool operator==(const DefaultPlain&) const = default;
};

struct[[= schemacpp::tag{"other"}]] TaggedOther {
  std::string other_only{};
  [[nodiscard]] bool operator==(const TaggedOther&) const = default;
};

using DefaultTaggedVariant = std::variant<DefaultPlain, TaggedOther>;

} // namespace streaming_parity

template <> struct schemacpp::adapter<streaming_parity::AdaptedCode> {
  using wire_type = int;
  static schemacpp::Result<streaming_parity::AdaptedCode> from_wire(const int wire) {
    ++streaming_parity::adapter_calls;
    if (wire < 0) {
      return std::unexpected(schemacpp::rejection("negative wire"));
    }
    return streaming_parity::AdaptedCode{wire};
  }
  static schemacpp::Result<int> to_wire(const streaming_parity::AdaptedCode& value) {
    return value.raw();
  }
};

TEST_CASE("streaming decode matches DOM decode across ordering, escapes, duplicates, "
          "options, and diagnostics") {
  using streaming_parity::Model;

  const auto check_parity = [](const std::string_view text,
                               const schemacpp::DecodeOptions options = {}) {
    const auto from_text = schemacpp::decode<Model>(text, options);
    const auto parsed = schemacpp::JsonView::parse(text);
    REQUIRE(parsed);
    const auto from_view = schemacpp::decode<Model>(*parsed, options);
    REQUIRE(from_text.has_value() == from_view.has_value());
    if (from_text) {
      CHECK(*from_text == *from_view);
      CHECK(schemacpp::encode(*from_text)->text == schemacpp::encode(*from_view)->text);
    } else {
      CHECK(from_text.error() == from_view.error());
    }
  };

  // Canonical order, out-of-order keys, tag-first / tag-last / escaped keys & UTF-8.
  check_parity(
      R"({"code":"ab","count":5,"counts":{"a":1,"b":2},"items":[{"text":"hi \"world\"","type":"alpha","value":7},{"extra":{"k":[1,2]},"nums":[3,4],"type":"beta"}],"owner":"ada","scores":{"x":9,"y":8},"tags":["t1","t2"]})");
  check_parity(
      R"({"tags":["t2","t1"],"scores":{"y":8,"x":9},"owner_name":"ada","items":[{"type":"beta","nums":[3,4],"extra":{"k":[1,2]}},{"\u0074ype":"al\u0070ha","value":7,"text":"caf\u00e9 \uD83D\uDE00"}],"counts":{"b":2,"a":1},"count":5,"code":"éé"})");

  // Duplicate keys (object, map, tagged variant): last-wins default & reject option.
  check_parity(
      R"({"code":"ab","count":5,"count":9,"counts":{"a":1,"a":2},"items":[{"type":"alpha","type":"beta","nums":[1],"extra":null}],"owner":"ada","scores":{"x":1,"x":2},"tags":[]})");
  check_parity(
      R"({"code":"ab","count":5,"count":9,"counts":{},"items":[],"owner":"ada","scores":{},"tags":[]})",
      schemacpp::DecodeOptions{.reject_duplicate_keys = true});

  // Unknown member, missing required fields, wrong types, and constraint violations.
  check_parity(
      R"({"code":"x","count":999,"counts":{},"extra_bad":1,"items":[{"type":"unknown"}],"scores":{},"tags":["a","a"]})");
  check_parity(
      R"({"code":"ab","counts":{},"items":[],"owner":"ada","scores":{},"tags":[]})",
      schemacpp::DecodeOptions{.require_all_members = true});
  check_parity(
      R"({"code":"ab","count":"7","counts":{},"items":[],"owner":"ada","scores":{},"tags":[]})",
      schemacpp::DecodeOptions{.coerce_scalars = true});
  check_parity(
      R"({"code":"ab","count":5,"counts":{},"items":[{"extra":{"b":1,"a":2},"nums":[],"type":"beta"}],"owner":"ada","scores":{},"tags":[]})",
      schemacpp::DecodeOptions{.canonicalize_json = true});

  // Deep nesting boundary: depth 256 succeeds, depth 257 fails identically.
  const std::string depth_256 = std::string(schemacpp::max_json_depth, '[') +
                                std::string(schemacpp::max_json_depth, ']');
  const std::string depth_257 = "[" + depth_256 + "]";
  CHECK(schemacpp::decode<schemacpp::Json>(depth_256).has_value());
  CHECK_FALSE(schemacpp::decode<schemacpp::Json>(depth_257).has_value());
}

TEST_CASE("streaming decode never invokes user callbacks twice on fallback") {
  using namespace streaming_parity;

  // Member + class validators: valid, validator fail, built-in constraint fail,
  // duplicate key fallback, and syntax error.
  member_check_calls = 0;
  class_validator_calls = 0;
  REQUIRE(schemacpp::decode<CheckedCallbacks>(R"({"label":"ok","x":5})"));
  CHECK(member_check_calls == 1);
  CHECK(class_validator_calls == 1);

  member_check_calls = 0;
  class_validator_calls = 0;
  const auto bad_member =
      schemacpp::decode<CheckedCallbacks>(R"({"label":"ok","x":-1})");
  REQUIRE_FALSE(bad_member);
  CHECK(member_check_calls == 1);
  CHECK(class_validator_calls == 0);
  CHECK(bad_member.error().message == "$.x must be positive");

  member_check_calls = 0;
  class_validator_calls = 0;
  const auto bad_class =
      schemacpp::decode<CheckedCallbacks>(R"({"label":"forbidden","x":5})");
  REQUIRE_FALSE(bad_class);
  CHECK(member_check_calls == 1);
  CHECK(class_validator_calls == 1);
  CHECK(bad_class.error().message == "$ forbidden label");

  member_check_calls = 0;
  class_validator_calls = 0;
  const auto dup_fallback =
      schemacpp::decode<CheckedCallbacks>(R"({"label":"ok","x":5,"x":6})");
  REQUIRE(dup_fallback);
  CHECK(dup_fallback->x == 6);
  CHECK(member_check_calls == 1);
  CHECK(class_validator_calls == 1);

  member_check_calls = 0;
  class_validator_calls = 0;
  CHECK_FALSE(schemacpp::decode<CheckedCallbacks>(R"({"label":"ok","x":5,})"));
  CHECK(member_check_calls == 0);
  CHECK(class_validator_calls == 0);

  // Normalizer and adapter models bypass streaming and invoke callbacks at most once.
  normalizer_calls = 0;
  REQUIRE(schemacpp::decode<NormalizedCallbacks>(R"({"count":1,"text":" hi"})"));
  CHECK(normalizer_calls == 1);

  normalizer_calls = 0;
  CHECK_FALSE(
      schemacpp::decode<NormalizedCallbacks>(R"({"count":"bad","text":" hi"})"));
  CHECK(normalizer_calls <= 1);

  adapter_calls = 0;
  REQUIRE(schemacpp::decode<AdaptedHolder>(R"({"code":4,"other":2})"));
  CHECK(adapter_calls == 1);

  adapter_calls = 0;
  CHECK_FALSE(schemacpp::decode<AdaptedHolder>(R"({"code":4,"other":"bad"})"));
  CHECK(adapter_calls <= 1);
}

TEST_CASE("streaming decode edge cases match DOM decode exactly") {
  using namespace streaming_parity;

  // 1. Constrained transparent integer alternative in numeric variant must not silently
  //    fall through to double when the integer fits the underlying type.
  using PortOrDouble = std::variant<Port, double>;
  const auto zero_port = schemacpp::decode<PortOrDouble>("0");
  const auto zero_port_view =
      schemacpp::decode<PortOrDouble>(*schemacpp::JsonView::parse("0"));
  REQUIRE_FALSE(zero_port);
  REQUIRE_FALSE(zero_port_view);
  CHECK(zero_port.error() == zero_port_view.error());
  const auto ok_port = schemacpp::decode<PortOrDouble>("8080");
  REQUIRE(ok_port);
  REQUIRE(std::holds_alternative<Port>(*ok_port));
  CHECK(std::get<Port>(*ok_port).value == 8080U);
  const auto big_double = schemacpp::decode<PortOrDouble>("70000");
  REQUIRE(big_double);
  REQUIRE(std::holds_alternative<double>(*big_double));
  CHECK(std::get<double>(*big_double) == 70000.0);

  // 2. Aliased member failing a user validator must report the supplied alias path.
  const auto alias_err = schemacpp::decode<AliasedValidated>(R"({"owner_name":"bad"})");
  const auto alias_err_view = schemacpp::decode<AliasedValidated>(
      *schemacpp::JsonView::parse(R"({"owner_name":"bad"})"));
  REQUIRE_FALSE(alias_err);
  REQUIRE_FALSE(alias_err_view);
  CHECK(alias_err.error() == alias_err_view.error());
  CHECK(alias_err.error().message == "$.owner_name rejected value");

  // 3. Recursive std::set<Node> with validator must bypass streaming so error ordering
  //    matches JSON array order identically to DOM.
  static_assert(!schemacpp::detail::can_stream_decode_v<RecursiveSetNode>);
  const std::string rec_json =
      R"({"children":[{"children":[],"x":-2},{"children":[],"x":-1}],"x":1})";
  const auto rec_text = schemacpp::decode<RecursiveSetNode>(rec_json);
  const auto rec_view =
      schemacpp::decode<RecursiveSetNode>(*schemacpp::JsonView::parse(rec_json));
  REQUIRE_FALSE(rec_text);
  REQUIRE_FALSE(rec_view);
  CHECK(rec_text.error() == rec_view.error());

  // 4. default_tag omitted (empty object, unique first key, and shared/reordered keys).
  for (const std::string_view input :
       {std::string_view{R"({})"}, std::string_view{R"({"label":"hi"})"},
        std::string_view{R"({"count":4,"label":"hi"})"},
        std::string_view{R"({"count":4,"label":"hi","type":"plain"})"},
        std::string_view{R"({"other_only":"ok","type":"other"})"}}) {
    const auto dt_text = schemacpp::decode<DefaultTaggedVariant>(input);
    const auto dt_view =
        schemacpp::decode<DefaultTaggedVariant>(*schemacpp::JsonView::parse(input));
    REQUIRE(dt_text);
    REQUIRE(dt_view);
    CHECK(*dt_text == *dt_view);
  }
}
