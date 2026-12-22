// Constraint annotations: the schema keywords each one writes, the values that
// decoding accepts and rejects at and around each bound, and every declaration
// the compiler rejects, with its diagnostic.

#include "mentions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <inplace_vector>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using schemacpp::items;
using schemacpp::length;
using schemacpp::multiple_of;
using schemacpp::pattern;
using schemacpp::range;

// ---- Constrained types -------------------------------------------------------

struct Ages {
  [[= range{.min = 0, .max = 150}]] std::int32_t inclusive{};
  [[= range{.exclusive_min = 0, .exclusive_max = 10}]] std::int64_t exclusive{};
  [[= range{.min = 1}]] std::uint32_t at_least{};
  [[= range{.max = 10}]] std::int16_t at_most{};
  [[= range{.min = -5, .exclusive_max = 5}]] std::int32_t mixed{};
};

// Covers every one-sided range bound on both signed and unsigned integer types.
struct OneSidedIntegerBounds {
  [[= range{.min = 1}]] std::int32_t signed_min;
  [[= range{.max = 10}]] std::int32_t signed_max;
  [[= range{.exclusive_min = 0}]] std::int64_t signed_emin;
  [[= range{.exclusive_max = 10}]] std::int16_t signed_emax;
  [[= range{.min = 1}]] std::uint64_t unsigned_min;
  [[= range{.max = 100}]] std::uint32_t unsigned_max;
  [[= range{.exclusive_min = 0}]] std::uint16_t unsigned_emin;
  [[= range{.exclusive_max = 100}]] std::uint16_t unsigned_emax;
};

struct Shares {
  [[= range{.exclusive_min = 0.0, .max = 1}]] double share{};
  [[= range{.min = -273.15}]] double celsius{};
  [[= range{.exclusive_max = 0.1f}]] float tiny{};
  [[= range{.min = 1e-7, .max = 1e300}]] double wide{};
  [[= range{.max = 100.0}]] std::int32_t whole{};
};

// Bounds where converting the parsed number to the member's type rounds: near
// 2.5 floats are 2^-22 apart, near 0.5 2^-24 and 2^-25, and from 2^53 doubles are
// 2 apart.
struct Narrowed {
  [[= range{.min = 0.5f, .max = 2.5f}]] float inclusive{};
  [[= range{.exclusive_min = 0.5f, .exclusive_max = 2.5f}]] float exclusive{};
  [[= multiple_of{0.75f}]] float step{};
  [[= range{.max = 9007199254740992.0}]] double big{};
  [[= range{.exclusive_max = 9007199254740996.0}]] double bigger{};
  [[= multiple_of{2}]] double even{};
};

// A float is written in fewer digits than it has, as a number a little below it
// (0.1f), above it (0.7f), or far from it (2^44 is written 1.7592186E13).
struct FloatBounds {
  [[= range{.min = 0.1f}]] float min_below{0.1f};
  [[= range{.max = 0.1f}]] float max_below{0.1f};
  [[= range{.min = 0.7f}]] float min_above{0.7f};
  [[= range{.max = 0.7f}]] float max_above{0.7f};
  [[= range{.exclusive_min = 0.1f}]] float over_below{1};
  [[= range{.exclusive_max = 0.1f}]] float under_below{0};
  [[= range{.exclusive_min = 0.7f}]] float over_above{1};
  [[= range{.exclusive_max = 0.7f}]] float under_above{0};
  [[= range{.min = -0.1f, .max = 0x1p44}]] float far{0};
  [[= multiple_of{0.25}]] float quarter{0};
};

struct Multiples {
  [[= multiple_of{6}]] float six{};
  [[= multiple_of{6}]] double wide_six{};
  [[= multiple_of{0.75}]] float step{};
  [[= multiple_of{0.75}]] double wide_step{};
};

// Bounds between two integers, on each side of zero. The schema's verdict on an
// integer compares it with the bound itself, not with the bound as an integer.
template <typename Number> struct BetweenIntegers {
  [[= range{.min = 2.5}]] Number min{};
  [[= range{.max = 2.5}]] Number max{};
  [[= range{.exclusive_min = 2.5}]] Number above{};
  [[= range{.exclusive_max = 2.5}]] Number below{};
  [[= range{.min = -2.5}]] Number negative_min{};
  [[= range{.max = -2.5}]] Number negative_max{};
  [[= range{.exclusive_min = -2.5}]] Number negative_above{};
  [[= range{.exclusive_max = -2.5}]] Number negative_below{};
};

// Bounds near and past the ends of the 64-bit integers, where doubles are hundreds
// of integers apart, and a multiple that is not whole.
struct Wide {
  [[= range{.min = 0x1p63}]] double from_2_63{};
  [[= range{.max = 0x1p63}]] double to_2_63{};
  [[= range{.min = 0x1p64}]] double from_2_64{};
  [[= range{.max = 0x1p64}]] double to_2_64{};
  [[= range{.min = -0x1p62}]] double from_minus_2_62{};
  [[= range{.max = -0x1p62}]] double to_minus_2_62{};
  [[= range{.min = -0x1p64}]] double from_minus_2_64{};
  [[= range{.max = -0x1p64}]] double to_minus_2_64{};
  [[= multiple_of{0.75}]] double step{};
};

struct Steps {
  [[= multiple_of{5}]] std::int32_t five{};
  [[= multiple_of{0.25}]] double quarter{};
  [[ = range{.max = 20}, = multiple_of{3} ]] std::uint16_t both{};
};

struct Texts {
  [[= length{.min = 1, .max = 3}]] std::string short_name;
  [[= length{.min = 2}]] std::string at_least_two;
  [[= length{.max = 1}]] std::string at_most_one;
  [[= pattern{R"(^\d+$)"}]] std::string digits;
  [[ = pattern{"^[a-z]+$"}, = length{.max = 8} ]] std::string slug;
};

struct Lists {
  [[= items{.min = 1, .max = 2}]] std::vector<std::int32_t> pair;
  [[= items{.max = 1}]] std::inplace_vector<std::string, 2> single;
};

struct[[= schemacpp::skip_null]] Optionals {
  [[ = schemacpp::description{"Percent"},
     = range{.min = 0, .max = 100} ]] std::optional<std::int32_t>
      percent;
  [[= items{.min = 1, .max = 3}]] std::optional<std::inplace_vector<std::uint16_t, 2>>
      flags;
  [[= length{.min = 2}]] std::optional<std::string> code;
};

struct Row {
  [[= range{.min = 0}]] std::int32_t age{};
};

struct Table {
  std::vector<Row> rows;
  Row header;
};

struct[[= schemacpp::tag{"circle"}]] Disc {
  [[= range{.exclusive_min = 0.0}]] double radius{};
};

struct[[= schemacpp::tag{"label"}]] Label {
  [[= length{.min = 1}]] std::string text;
};

using Mark = std::variant<Disc, Label>;

struct Canvas {
  std::vector<Mark> marks;
};

// A default outside its own constraint: an absent member keeps it unchecked.
struct Counter {
  [[= range{.min = 1}]] std::int32_t count = 0;
};

// A renamed member is bounded, and reported, under its wire name.
struct Budget {
  [[ = schemacpp::name{"max_tokens"},
     = range{.min = 1, .max = 4096} ]] std::uint32_t limit{};
};

struct Many {
  std::vector<Row> rows;
};

using schemacpp::IssueKind;

// A double as a schema spells a bound, which the encoder spells the same way.
[[nodiscard]] constexpr std::string spelled(const double value) {
  std::string text{};
  schemacpp::detail::append_canonical_double(text, value);
  return text;
}

template <typename Type>
[[nodiscard]] schemacpp::Result<Type> decode_text(const std::string_view text) {
  return schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}});
}

// Each issue as `kind path reason`, so a failed comparison shows all three.
[[nodiscard]] std::vector<std::string> issue_lines(const schemacpp::Error& error) {
  std::vector<std::string> lines{};
  for (const auto& issue : error.issues) {
    const std::string_view kind = schemacpp::enumerator_name(issue.kind);
    lines.push_back(std::string{kind.empty() ? "an undeclared enumerator" : kind} +
                    " " + schemacpp::json_path(issue.path) + " " + issue.reason);
  }
  return lines;
}

// The issues of a decode that must fail, after checking that its messages are
// one line per issue, the same for the host and the model.
template <typename Type>
[[nodiscard]] std::vector<std::string> rejection(const std::string_view text) {
  const auto decoded = decode_text<Type>(text);
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().message == decoded.error().model_message);
  return issue_lines(decoded.error());
}

} // namespace

// ---- Schemas -----------------------------------------------------------------

// An integer emits only the range's bounds, except that an unsigned integer
// emits "minimum":0 when no lower bound is set.
static_assert(
    schemacpp::schema_v<Ages> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("inclusive":{"default":0,"maximum":150,"minimum":0,"type":"integer"},)"
    R"("exclusive":{"default":0,"exclusiveMaximum":10,"exclusiveMinimum":0,"type":"integer"},)"
    R"("at_least":{"default":0,"minimum":1,"type":"integer"},)"
    R"("at_most":{"default":0,"maximum":10,"type":"integer"},)"
    R"("mixed":{"default":0,"exclusiveMaximum":5,"minimum":-5,"type":"integer"}},)"
    R"("required":[],"type":"object"})");

// Signed integers emit only author-written bounds. Unsigned integers emit
// "minimum":0 when no lower bound is written, and replace it when min or
// exclusive_min is written (never emitting both minimum and exclusiveMinimum).
static_assert(
    schemacpp::schema_v<OneSidedIntegerBounds> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("signed_min":{"minimum":1,"type":"integer"},)"
    R"("signed_max":{"maximum":10,"type":"integer"},)"
    R"("signed_emin":{"exclusiveMinimum":0,"type":"integer"},)"
    R"("signed_emax":{"exclusiveMaximum":10,"type":"integer"},)"
    R"("unsigned_min":{"minimum":1,"type":"integer"},)"
    R"("unsigned_max":{"maximum":100,"minimum":0,"type":"integer"},)"
    R"("unsigned_emin":{"exclusiveMinimum":0,"type":"integer"},)"
    R"("unsigned_emax":{"exclusiveMaximum":100,"minimum":0,"type":"integer"}},)"
    R"("required":["signed_min","signed_max","signed_emin","signed_emax",)"
    R"("unsigned_min","unsigned_max","unsigned_emin",)"
    R"("unsigned_emax"],)"
    R"("type":"object"})");

// A floating-point bound is spelled as the encoder spells the number, a float bound
// in a float's digits, and a whole bound of an integer as an integer.
static_assert(
    schemacpp::schema_v<Shares> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("share":{"default":0,"exclusiveMinimum":0,"maximum":1,"type":"number"},)"
    R"("celsius":{"default":0,"minimum":-273.15,"type":"number"},)"
    R"("tiny":{"default":0,"exclusiveMaximum":0.1,"type":"number"},)"
    R"("wide":{"default":0,"maximum":1E300,"minimum":1E-7,"type":"number"},)"
    R"("whole":{"default":0,"maximum":100,"type":"integer"}},)"
    R"("required":[],"type":"object"})");

// A float bound is the number a float on it is written as.
static_assert(
    mentions(schemacpp::schema_v<FloatBounds>,
             R"("min_below":{"default":0.1,"minimum":0.1,"type":"number"},)"
             R"("max_below":{"default":0.1,"maximum":0.1,"type":"number"},)"
             R"("min_above":{"default":0.7,"minimum":0.7,"type":"number"},)"
             R"("max_above":{"default":0.7,"maximum":0.7,"type":"number"},)"));
static_assert(mentions(
    schemacpp::schema_v<FloatBounds>,
    R"("far":{"default":0,"maximum":17592186000000,"minimum":-0.1,"type":"number"})"));

static_assert(
    schemacpp::schema_v<Steps> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("five":{"default":0,"multipleOf":5,"type":"integer"},)"
    R"("quarter":{"default":0,"multipleOf":0.25,"type":"number"},)"
    R"("both":{"default":0,"maximum":20,"minimum":0,"multipleOf":3,"type":"integer"}},)"
    R"("required":[],"type":"object"})");

// A pattern is written as a JSON string, escapes and all.
static_assert(
    schemacpp::schema_v<Texts> ==
    R"({"additionalProperties":false,"properties":{)"
    R"("short_name":{"maxLength":3,"minLength":1,"type":"string"},)"
    R"("at_least_two":{"minLength":2,"type":"string"},)"
    R"("at_most_one":{"maxLength":1,"type":"string"},)"
    R"("digits":{"pattern":"^\\d+$","type":"string"},)"
    R"("slug":{"maxLength":8,"pattern":"^[a-z]+$","type":"string"}},)"
    R"("required":["short_name","at_least_two","at_most_one","digits","slug"],)"
    R"("type":"object"})");

static_assert(schemacpp::schema_v<Lists> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("pair":{"items":{"type":"integer"},)"
              R"("maxItems":2,"minItems":1,"type":"array"},)"
              R"("single":{"items":{"type":"string"},"maxItems":1,"type":"array"}},)"
              R"("required":["pair","single"],"type":"object"})");

// An optional's constraints bound its engaged value, so they go inside anyOf and
// null stays allowed; a description stays beside anyOf.
static_assert(schemacpp::schema_v<Optionals> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("percent":{"anyOf":[{"maximum":100,"minimum":0,"type":"integer"},)"
              R"({"type":"null"}],"description":"Percent"},)"
              R"("flags":{"anyOf":[{"items":{"minimum":0,"type":"integer"},)"
              R"("maxItems":2,"minItems":1,"type":"array"},)"
              R"({"type":"null"}]},)"
              R"("code":{"anyOf":[{"minLength":2,"type":"string"},{"type":"null"}]}},)"
              R"("required":[],"type":"object"})");

static_assert(schemacpp::schema_v<Mark> ==
              R"({"anyOf":[{"additionalProperties":false,"properties":{)"
              R"("type":{"enum":["circle"],"type":"string"},)"
              R"("radius":{"default":0,"exclusiveMinimum":0,"type":"number"}},)"
              R"("required":["type"],"type":"object"},)"
              R"({"additionalProperties":false,"properties":{)"
              R"("type":{"enum":["label"],"type":"string"},)"
              R"("text":{"minLength":1,"type":"string"}},"required":["type","text"],)"
              R"("type":"object"}]})");

// ---- Decoding ----------------------------------------------------------------

TEST_CASE("integer ranges accept their bounds and reject the values past them") {
  CHECK(decode_text<Ages>(R"({"inclusive":0})"));
  CHECK(decode_text<Ages>(R"({"inclusive":1})"));
  CHECK(decode_text<Ages>(R"({"inclusive":149})"));
  CHECK(decode_text<Ages>(R"({"inclusive":150})"));
  CHECK(rejection<Ages>(R"({"inclusive":-1})") ==
        std::vector<std::string>{"violated_constraint $.inclusive must be at least 0"});
  CHECK(
      rejection<Ages>(R"({"inclusive":151})") ==
      std::vector<std::string>{"violated_constraint $.inclusive must be at most 150"});

  CHECK(decode_text<Ages>(R"({"exclusive":1})"));
  CHECK(decode_text<Ages>(R"({"exclusive":9})"));
  CHECK(rejection<Ages>(R"({"exclusive":0})") ==
        std::vector<std::string>{
            "violated_constraint $.exclusive must be greater than 0"});
  CHECK(
      rejection<Ages>(R"({"exclusive":10})") ==
      std::vector<std::string>{"violated_constraint $.exclusive must be less than 10"});

  CHECK(decode_text<Ages>(R"({"at_least":1,"at_most":10,"mixed":-5})"));
  CHECK(decode_text<Ages>(R"({"at_least":4294967295,"at_most":-32768,"mixed":4})"));
  CHECK(rejection<Ages>(R"({"at_least":0,"at_most":11,"mixed":5})") ==
        std::vector<std::string>{"violated_constraint $.at_least must be at least 1",
                                 "violated_constraint $.at_most must be at most 10",
                                 "violated_constraint $.mixed must be less than 5"});

  // The type's own range is still checked first, as its own kind of issue.
  CHECK(rejection<Ages>(R"({"at_least":4294967296,"inclusive":2.5})") ==
        std::vector<std::string>{"wrong_type $.inclusive must be an integer",
                                 "out_of_range $.at_least must be at most 4294967295"});
}

// The nearest value that the type holds need not be in the range, so an error that
// named it would send a model from one refusal to the next.
TEST_CASE("an integer outside both its type and its range is told of the range") {
  struct[[= schemacpp::transparent]] Port {
    [[= schemacpp::range{.min = 1024}]] std::uint16_t number{1024};
  };
  struct Query {
    [[= schemacpp::range{.min = 1}]] std::size_t limit{1};
    [[= schemacpp::range{.max = 50}]] std::int32_t count{};
    [[= schemacpp::range{.exclusive_min = 0, .exclusive_max = 9}]] std::uint16_t digit{
        1};
    [[= schemacpp::range{.min = 5}]] std::optional<std::uint32_t> from{};
    Port port{};
    std::size_t bare{};
  };
  using Lines = std::vector<std::string>;
  CHECK(
      rejection<Query>(
          R"({"limit":-1,"count":2147483648,"digit":-1,"from":-1,"port":-1,"bare":-1})") ==
      Lines{"out_of_range $.limit must be at least 1",
            "out_of_range $.count must be at most 50",
            "out_of_range $.digit must be greater than 0",
            "out_of_range $.from must be at least 5",
            "out_of_range $.port must be at least 1024",
            "out_of_range $.bare must be at least 0"});
  // The range has no end on the other side, or a closer one.
  CHECK(rejection<Query>(
            R"({"count":-2147483649,"digit":65536,"from":4294967296,"port":65536})") ==
        Lines{"out_of_range $.count must be at least -2147483648",
              "out_of_range $.digit must be less than 9",
              "out_of_range $.from must be at most 4294967295",
              "out_of_range $.port must be at most 65535"});
  CHECK(rejection<Query>(R"({"limit":0})") ==
        Lines{"violated_constraint $.limit must be at least 1"});

  // A full report has no issue for the limit, and the last one stays as it was.
  struct Batch {
    std::vector<std::size_t> sizes{};
    [[= schemacpp::range{.min = 1}]] std::size_t limit{1};
  };
  std::string sizes{"-1"};
  for (std::size_t index = 1; index < schemacpp::max_issues; ++index) {
    sizes += ",-1";
  }
  const auto full = rejection<Batch>(R"({"sizes":[)" + sizes + R"(],"limit":-1})");
  REQUIRE(full.size() == schemacpp::max_issues);
  CHECK(full.back() == "out_of_range $.sizes[63] must be at least 0");
}

TEST_CASE("floating-point ranges compare the decoded value with the exact bound") {
  // The double next to a bound, towards `direction`, as a one-member object.
  const auto next_to = [](const std::string_view key, const double bound,
                          const double direction) {
    return R"({")" + std::string{key} + R"(":)" +
           spelled(std::nextafter(bound, direction)) + "}";
  };
  constexpr double up = std::numeric_limits<double>::infinity();

  CHECK(decode_text<Shares>(R"({"share":1})"));
  CHECK(decode_text<Shares>(next_to("share", 1.0, 0.0)));
  CHECK(decode_text<Shares>(next_to("share", 0.0, 1.0)));
  CHECK(rejection<Shares>(next_to("share", 1.0, up)) ==
        std::vector<std::string>{"violated_constraint $.share must be at most 1"});
  CHECK(rejection<Shares>(R"({"share":0})") ==
        std::vector<std::string>{"violated_constraint $.share must be greater than 0"});
  CHECK(rejection<Shares>(R"({"share":-0.0})") ==
        std::vector<std::string>{"violated_constraint $.share must be greater than 0"});

  CHECK(decode_text<Shares>(R"({"celsius":-273.15})"));
  CHECK(decode_text<Shares>(next_to("celsius", -273.15, up)));
  CHECK(rejection<Shares>(next_to("celsius", -273.15, -up)) ==
        std::vector<std::string>{
            "violated_constraint $.celsius must be at least -273.15"});

  // 0.1 is the bound, 0.1f. A number just below it rounds to it, so the exclusive
  // maximum rejects that in words of its own; the float just below it is accepted.
  CHECK(decode_text<Shares>(R"({"tiny":0.099999994})"));
  CHECK(rejection<Shares>(R"({"tiny":0.1})") ==
        std::vector<std::string>{"violated_constraint $.tiny must be less than 0.1"});
  CHECK(rejection<Shares>(R"({"tiny":0.0999999999})") ==
        std::vector<std::string>{"violated_constraint $.tiny must be less than 0.1 "
                                 "even once rounded to single precision"});

  CHECK(decode_text<Shares>(R"({"wide":1E300})"));
  CHECK(decode_text<Shares>(R"({"wide":1E-7})"));
  CHECK(decode_text<Shares>(next_to("wide", 1e300, 0.0)));
  CHECK(decode_text<Shares>(next_to("wide", 1e-7, up)));
  CHECK(rejection<Shares>(next_to("wide", 1e300, up)) ==
        std::vector<std::string>{"violated_constraint $.wide must be at most 1E300"});
  CHECK(rejection<Shares>(next_to("wide", 1e-7, 0.0)) ==
        std::vector<std::string>{"violated_constraint $.wide must be at least 1E-7"});

  CHECK(decode_text<Shares>(R"({"whole":100})"));
  CHECK(rejection<Shares>(R"({"whole":101})") ==
        std::vector<std::string>{"violated_constraint $.whole must be at most 100"});
}

// Whether FloatBounds accepts `value` as the member `Member`: as a value, as the text
// encode writes for it, and as its digits written out in full, or not at all.
template <auto Member> bool accepts_float(const float value) {
  FloatBounds bounds{};
  bounds.*Member = value;
  const auto text = schemacpp::encode(bounds).value().text;
  CAPTURE(text);
  const auto valid = schemacpp::validate(bounds);
  const auto checked = schemacpp::encode(bounds, {.validate = true});
  const auto decoded = schemacpp::decode<FloatBounds>(text);
  REQUIRE(checked.has_value() == valid.has_value());
  REQUIRE(decoded.has_value() == valid.has_value());
  if (!valid) {
    REQUIRE((decoded.error().issues == valid.error().issues));
  }
  return valid.has_value();
}

TEST_CASE("a float meets a bound exactly when the number written for it does") {
  using Bounds = FloatBounds;
  const auto after = [](const float value) { return std::nextafter(value, 1e30F); };
  const auto before = [](const float value) { return std::nextafter(value, -1e30F); };
  for (const float bound : {0.1F, 0.7F}) {
    CAPTURE(bound);
    const bool tenth = bound == 0.1F;
    const auto min =
        tenth ? &accepts_float<&Bounds::min_below> : &accepts_float<&Bounds::min_above>;
    const auto max =
        tenth ? &accepts_float<&Bounds::max_below> : &accepts_float<&Bounds::max_above>;
    const auto over = tenth ? &accepts_float<&Bounds::over_below>
                            : &accepts_float<&Bounds::over_above>;
    const auto under = tenth ? &accepts_float<&Bounds::under_below>
                             : &accepts_float<&Bounds::under_above>;
    CHECK_FALSE(min(before(bound)));
    CHECK(min(bound));
    CHECK(min(after(bound)));
    CHECK(max(before(bound)));
    CHECK(max(bound));
    CHECK_FALSE(max(after(bound)));
    CHECK_FALSE(over(bound));
    CHECK(over(after(bound)));
    CHECK_FALSE(under(bound));
    CHECK(under(before(bound)));
  }
  CHECK(accepts_float<&Bounds::far>(-0.1F));
  CHECK_FALSE(accepts_float<&Bounds::far>(before(-0.1F)));
  CHECK(accepts_float<&Bounds::far>(0x1p44F));
  CHECK_FALSE(accepts_float<&Bounds::far>(after(0x1p44F)));

  // The bound is the short number, in the text as in the schema.
  CHECK(decode_text<Bounds>(R"({"max_below":0.1})"));
  CHECK(
      rejection<Bounds>(R"({"max_below":0.10000000149011612})") ==
      std::vector<std::string>{"violated_constraint $.max_below must be at most 0.1"});
  CHECK(
      rejection<Bounds>(R"({"min_above":0.699999988079071})") ==
      std::vector<std::string>{"violated_constraint $.min_above must be at least 0.7"});
  CHECK(rejection<Bounds>(R"({"far":17592186044416})") ==
        std::vector<std::string>{
            "violated_constraint $.far must be at most 17592186000000"});
}

TEST_CASE("a float is a multiple exactly when the number written for it is") {
  using Bounds = FloatBounds;
  CHECK(accepts_float<&Bounds::quarter>(524288.25F));
  CHECK_FALSE(accepts_float<&Bounds::quarter>(524288.3F));
  CHECK(accepts_float<&Bounds::quarter>(2097152.5F));
  // A float has no digits left for this quarter: it is written 2097152.2.
  CHECK_FALSE(accepts_float<&Bounds::quarter>(2097152.25F));
  CHECK(rejection<Bounds>(R"({"quarter":2097152.25})") ==
        std::vector<std::string>{"violated_constraint $.quarter must be a multiple of "
                                 "0.25 even once rounded to single precision"});
}

// What can be told from the digits of a number as it is written, without dividing it:
// whether they add up to a multiple of 3, and how they end.
struct Written {
  explicit Written(const std::string_view text) {
    const auto split = std::min(text.find_first_of("eE"), text.size());
    if (split < text.size()) {
      exponent = std::stoi(std::string{text.substr(split + 1)});
    }
    bool fraction = false;
    for (const char character : text.substr(0, split)) {
      if (character == '.') {
        fraction = true;
      } else if (character != '-') {
        digits += character;
        exponent -= fraction ? 1 : 0;
      }
    }
    while (digits.ends_with('0')) {
      digits.pop_back();
      ++exponent;
    }
  }

  [[nodiscard]] bool threefold() const {
    int sum = 0;
    for (const char digit : digits) {
      sum += digit - '0';
    }
    return sum % 3 == 0;
  }
  [[nodiscard]] bool of_six() const {
    const bool even = exponent > 0 || digits.empty() || (digits.back() - '0') % 2 == 0;
    return threefold() && exponent >= 0 && even;
  }
  [[nodiscard]] bool of_three_quarters() const {
    return threefold() &&
           (exponent >= 0 || (exponent == -1 && digits.ends_with('5')) ||
            (exponent == -2 && (digits.ends_with("25") || digits.ends_with("75"))));
  }

  std::string digits{};
  int exponent{};
};

template <auto Member, typename Number>
void check_multiples(const std::vector<Number>& values, const auto& expected) {
  std::size_t accepted = 0;
  std::size_t mismatches = 0;
  std::size_t written_in_full = 0;
  for (const Number value : values) {
    if (!std::isfinite(value)) {
      continue;
    }
    Multiples model{};
    model.*Member = value;
    const auto text = schemacpp::encode(value).value().text;
    const bool wanted = std::invoke(expected, Written{text});
    // More digits than any shortest decimal has.
    written_in_full += Written{text}.digits.size() > 17 ? 1U : 0U;
    accepted += wanted ? 1U : 0U;
    if ((schemacpp::encode(model, {.validate = true}).has_value() != wanted ||
         decode_text<Multiples>(schemacpp::encode(model).value().text).has_value() !=
             wanted) &&
        ++mismatches <= 5) {
      UNSCOPED_INFO(text << (wanted ? " is a multiple" : " is no multiple"));
    }
  }
  CHECK(mismatches == 0);
  CHECK(accepted > values.size() / 20);
  CHECK(accepted < values.size() / 2);
  CHECK((written_in_full > 0) == std::same_as<Number, double>);
}

TEST_CASE("a multiple is told from the decimal that is written") {
  std::mt19937_64 generator{20261222};
  std::vector<float> floats{2.9e22F, 3e22F, std::numeric_limits<float>::max()};
  std::vector<double> doubles{2.9e22, 3e22, std::numeric_limits<double>::max()};
  for (int sample = 0; sample < 5000; ++sample) {
    const auto bits = generator();
    floats.push_back(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
    doubles.push_back(std::bit_cast<double>(bits));
    // Near the end of what each type can count, where its last digits are lost.
    const auto quarters = static_cast<double>(generator() % 4096) * 0.25;
    floats.push_back(std::ldexp(1.0F, sample % 30) + static_cast<float>(quarters));
    doubles.push_back(std::ldexp(1.0, sample % 60) + quarters);
    doubles.push_back(std::ldexp(static_cast<double>(bits), sample % 8));
    doubles.push_back(-doubles.back());
  }
  check_multiples<&Multiples::six>(floats, &Written::of_six);
  check_multiples<&Multiples::wide_six>(doubles, &Written::of_six);
  check_multiples<&Multiples::step>(floats, &Written::of_three_quarters);
  check_multiples<&Multiples::wide_step>(doubles, &Written::of_three_quarters);
}

TEST_CASE("a multiple is not told from the double nearest to a decimal") {
  // The digits of 2.9E22 add up to 11, but the nearest double is a multiple of 3.
  static_assert(2.9e22 == 28999999999999997902848.0);
  const auto refused = [](const std::string& member) {
    return std::vector<std::string>{"violated_constraint $." + member +
                                    " must be a multiple of 6"};
  };
  CHECK(rejection<Multiples>(R"({"six":2.9E22})") == refused("six"));
  CHECK(rejection<Multiples>(R"({"wide_six":2.9E22})") == refused("wide_six"));
  CHECK(rejection<Multiples>(R"({"wide_six":29000000000000000000000})") ==
        refused("wide_six"));
  constexpr schemacpp::EncodeOptions checked{.validate = true};
  CHECK_FALSE(schemacpp::encode(Multiples{.six = 2.9e22F}, checked));
  CHECK_FALSE(schemacpp::encode(Multiples{.wide_six = 2.9e22}, checked));

  CHECK(schemacpp::encode(Multiples{.six = 3e22F, .wide_six = 3e22}, checked));
  CHECK(decode_text<Multiples>(
      R"({"six":3E22,"wide_six":30000000000000000000000.0,"step":0.750e2,"wide_step":-0E999})"));
  // This one is a multiple as it is spelled, and is written back as 2.9E22.
  CHECK(rejection<Multiples>(R"({"wide_six":28999999999999997902848})") ==
        std::vector<std::string>{"violated_constraint $.wide_six must be a multiple of "
                                 "6 even once rounded to double precision"});
}

TEST_CASE("a floating-point member's number is checked as parsed, then as stored") {
  // The schema's verdict comes first: these numbers miss a bound or a multiple,
  // though each would round onto a float or double that meets it.
  CHECK(
      rejection<Narrowed>(R"({"inclusive":2.50000001})") ==
      std::vector<std::string>{"violated_constraint $.inclusive must be at most 2.5"});
  CHECK(
      rejection<Narrowed>(R"({"inclusive":0.49999999})") ==
      std::vector<std::string>{"violated_constraint $.inclusive must be at least 0.5"});
  CHECK(rejection<Narrowed>(R"({"step":0.75000001})") ==
        std::vector<std::string>{
            "violated_constraint $.step must be a multiple of 0.75"});
  // 2^53 + 1 is read as the integer it is, not as the 2^53 it would round to.
  CHECK(rejection<Narrowed>(R"({"big":9007199254740993})") ==
        std::vector<std::string>{
            "violated_constraint $.big must be at most 9007199254740992"});
  CHECK(rejection<Narrowed>(R"({"even":9007199254740993})") ==
        std::vector<std::string>{"violated_constraint $.even must be a multiple of 2"});
  CHECK(rejection<Narrowed>(R"({"even":-9007199254740993})") ==
        std::vector<std::string>{"violated_constraint $.even must be a multiple of 2"});

  // These meet the schema, but the value the host would get does not.
  CHECK(
      rejection<Narrowed>(R"({"exclusive":2.4999999})") ==
      std::vector<std::string>{"violated_constraint $.exclusive must be less than 2.5 "
                               "even once rounded to single precision"});
  CHECK(rejection<Narrowed>(R"({"exclusive":0.50000001})") ==
        std::vector<std::string>{"violated_constraint $.exclusive must be greater than "
                                 "0.5 even once rounded to single precision"});
  // 33554433 is 0.75 * 44739244, and the float it rounds to, 33554432, is no
  // multiple of 0.75.
  CHECK(rejection<Narrowed>(R"({"step":33554433})") ==
        std::vector<std::string>{"violated_constraint $.step must be a multiple of "
                                 "0.75 even once rounded to single precision"});
  // 2^53 + 3 rounds, ties to even, to 2^53 + 4.
  CHECK(rejection<Narrowed>(R"({"bigger":9007199254740995})") ==
        std::vector<std::string>{"violated_constraint $.bigger must be less than "
                                 "9007199254740996 even once rounded to double "
                                 "precision"});

  // At the bounds and just within them, both checks pass.
  CHECK(decode_text<Narrowed>(R"({"exclusive":2.4999998,"inclusive":2.5,"step":1.5})"));
  CHECK(
      decode_text<Narrowed>(R"({"exclusive":0.5000001,"inclusive":0.5,"step":-0.75})"));
  CHECK(decode_text<Narrowed>(
      R"({"big":9007199254740992,"bigger":9007199254740994,"even":9007199254740994})"));
}

// Checks that `integer` as the member `key` of a Type, written as a number and as
// a string that is coerced, breaks the rule `reason` states, or that it is accepted
// when `reason` is empty.
template <typename Type>
void check_integer(const std::string_view key, const std::string_view integer,
                   const std::string_view reason) {
  CAPTURE(key, integer);
  const std::string member = R"({")" + std::string{key} + R"(":)";
  const auto written = schemacpp::decode<Type>(member + std::string{integer} + "}");
  const auto coerced = schemacpp::decode<Type>(
      member + '"' + std::string{integer} + R"("})", {.coerce_scalars = true});
  std::vector<std::string> expected{};
  if (!reason.empty()) {
    expected.push_back("violated_constraint $." + std::string{key} + " " +
                       std::string{reason});
  }
  CHECK((written ? std::vector<std::string>{} : issue_lines(written.error())) ==
        expected);
  CHECK((coerced ? std::vector<std::string>{} : issue_lines(coerced.error())) ==
        expected);
}

TEMPLATE_TEST_CASE("an integer is compared with a fractional bound exactly", "", float,
                   double) {
  const auto check = [](const std::string_view key, const int integer,
                        const bool accepted, const std::string_view reason) {
    check_integer<BetweenIntegers<TestType>>(key, std::to_string(integer),
                                             accepted ? "" : reason);
  };
  for (int integer = -4; integer <= 4; ++integer) {
    check("min", integer, integer >= 3, "must be at least 2.5");
    check("max", integer, integer <= 2, "must be at most 2.5");
    check("above", integer, integer >= 3, "must be greater than 2.5");
    check("below", integer, integer <= 2, "must be less than 2.5");
    check("negative_min", integer, integer >= -2, "must be at least -2.5");
    check("negative_max", integer, integer <= -3, "must be at most -2.5");
    check("negative_above", integer, integer >= -2, "must be greater than -2.5");
    check("negative_below", integer, integer <= -3, "must be less than -2.5");
  }
}

TEST_CASE("an integer that a double cannot hold is checked as the integer it is") {
  // Each rejected integer is one past the bound, and rounds onto it.
  check_integer<Wide>("from_2_63", "9223372036854775808", "");
  check_integer<Wide>("from_2_63", "9223372036854775807",
                      "must be at least 9.223372036854776E18");
  check_integer<Wide>("to_2_63", "9223372036854775808", "");
  check_integer<Wide>("to_2_63", "9223372036854775809",
                      "must be at most 9.223372036854776E18");
  check_integer<Wide>("from_2_64", "18446744073709551615",
                      "must be at least 1.8446744073709552E19");
  check_integer<Wide>("from_minus_2_62", "-4611686018427387904", "");
  check_integer<Wide>("from_minus_2_62", "-4611686018427387905",
                      "must be at least -4.611686018427388E18");
  check_integer<Wide>("to_minus_2_62", "-4611686018427387904", "");
  check_integer<Wide>("to_minus_2_62", "-4611686018427387903",
                      "must be at most -4.611686018427388E18");

  // Bounds that no integer of the parser's reaches.
  check_integer<Wide>("to_2_64", "18446744073709551615", "");
  check_integer<Wide>("to_2_64", "-1", "");
  check_integer<Wide>("from_minus_2_64", "-9223372036854775808", "");
  check_integer<Wide>("from_minus_2_64", "0", "");
  check_integer<Wide>("to_minus_2_64", "-9223372036854775808",
                      "must be at most -1.8446744073709552E19");

  // 2^53 + 3 rounds to 2^53 + 4, which is a multiple of 0.75.
  check_integer<Wide>("step", "3", "");
  check_integer<Wide>("step", "-3", "");
  check_integer<Wide>("step", "4", "must be a multiple of 0.75");
  check_integer<Wide>("step", "-4", "must be a multiple of 0.75");
  check_integer<Wide>("step", "9007199254740995", "must be a multiple of 0.75");
  check_integer<Wide>("step", "9007199254740996", "");
}

TEST_CASE("multiple_of accepts exact multiples only") {
  CHECK(decode_text<Steps>(R"({"five":0})"));
  CHECK(decode_text<Steps>(R"({"five":-10})"));
  CHECK(decode_text<Steps>(R"({"five":2147483645})"));
  CHECK(rejection<Steps>(R"({"five":7})") ==
        std::vector<std::string>{"violated_constraint $.five must be a multiple of 5"});
  CHECK(rejection<Steps>(R"({"five":-2147483648})") ==
        std::vector<std::string>{"violated_constraint $.five must be a multiple of 5"});

  CHECK(decode_text<Steps>(R"({"quarter":0.75})"));
  CHECK(decode_text<Steps>(R"({"quarter":-1E300})"));
  CHECK(rejection<Steps>(R"({"quarter":0.3})") ==
        std::vector<std::string>{
            "violated_constraint $.quarter must be a multiple of 0.25"});

  // Every constraint a value misses is reported, in declaration order.
  CHECK(decode_text<Steps>(R"({"both":18})"));
  CHECK(rejection<Steps>(R"({"both":22})") ==
        std::vector<std::string>{"violated_constraint $.both must be at most 20",
                                 "violated_constraint $.both must be a multiple of 3"});
}

TEST_CASE("string lengths count code points, not bytes") {
  // "né!" is three code points in four bytes, and each emoji is one in four.
  CHECK(decode_text<Texts>(R"({"at_least_two":"é!","at_most_one":"😀","digits":"x",)"
                           R"("short_name":"né!","slug":"abc"})"));
  CHECK(decode_text<Texts>(R"({"at_least_two":"😀😀","at_most_one":"","digits":"",)"
                           R"("short_name":"😀😀😀","slug":""})"));
  // An escaped surrogate pair is one code point.
  CHECK(decode_text<Texts>(R"({"at_least_two":"ab","at_most_one":"😀",)"
                           R"("digits":"","short_name":"a","slug":""})"));
  CHECK(rejection<Texts>(R"({"at_least_two":"é","at_most_one":"éé","digits":"",)"
                         R"("short_name":"néé!","slug":"abcdefghi"})") ==
        std::vector<std::string>{
            "violated_constraint $.short_name must have at most 3 characters",
            "violated_constraint $.at_least_two must have at least 2 characters",
            "violated_constraint $.at_most_one must have at most 1 character",
            "violated_constraint $.slug must have at most 8 characters"});
  CHECK(rejection<Texts>(R"({"at_least_two":"ab","at_most_one":"","digits":"",)"
                         R"("short_name":"","slug":""})") ==
        std::vector<std::string>{
            "violated_constraint $.short_name must have at least 1 character"});
}

TEST_CASE("a pattern is the schema's alone and decoding does not check it") {
  const auto decoded = decode_text<Texts>(R"({"at_least_two":"ab","at_most_one":"",)"
                                          R"("digits":"not digits","short_name":"a",)"
                                          R"("slug":"UPPER"})");
  REQUIRE(decoded);
  CHECK(decoded->digits == "not digits");
  CHECK(decoded->slug == "UPPER");
}

TEST_CASE("item counts bound vectors") {
  CHECK(decode_text<Lists>(R"({"pair":[1],"single":[]})"));
  CHECK(decode_text<Lists>(R"({"pair":[1,2],"single":["s"]})"));
  CHECK(rejection<Lists>(R"({"pair":[],"single":["a","b"]})") ==
        std::vector<std::string>{
            "violated_constraint $.pair must have at least 1 item",
            "violated_constraint $.single must have at most 1 item"});
  CHECK(
      rejection<Lists>(R"({"pair":[1,2,3],"single":[]})") ==
      std::vector<std::string>{"violated_constraint $.pair must have at most 2 items"});

  // A maximum is checked before any element, as for a map's properties.
  CHECK(
      rejection<Lists>(R"({"pair":[1,"x",3],"single":[]})") ==
      std::vector<std::string>{"violated_constraint $.pair must have at most 2 items"});
  // Within the maximum, a vector whose elements fail has no value to count.
  CHECK(rejection<Lists>(R"({"pair":["x"],"single":[]})") ==
        std::vector<std::string>{"wrong_type $.pair[0] must be an integer"});
}

TEST_CASE("inplace_vector checks capacity before decoding any elements") {
  using Empty = std::inplace_vector<int, 0>;
  static_assert(schemacpp::schema_v<Empty> ==
                R"({"items":{"type":"integer"},"maxItems":0,"type":"array"})");
  CHECK(decode_text<Empty>("[]"));
  CHECK(rejection<Empty>("[1]") ==
        std::vector<std::string>{"wrong_size $ must have at most 0 items"});
  CHECK(rejection<Optionals>(R"({"flags":[false,1,2]})") ==
        std::vector<std::string>{"wrong_size $.flags must have at most 2 items"});
  CHECK(rejection<Optionals>(R"({"flags":[0,-1]})") ==
        std::vector<std::string>{"out_of_range $.flags[1] must be at least 0"});

  using Flags = std::variant<int, std::inplace_vector<bool, 2>>;
  auto full = schemacpp::decode<Flags>(
      R"("[\"true\",false]")", {.coerce_scalars = true, .coerce_structures = true});
  REQUIRE(full);
  CHECK(schemacpp::encode(*full)->text == "[true,false]");
  const auto invalid = schemacpp::validate(std::inplace_vector<Row, 2>{{1}, {-1}});
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().message == "$[1].age must be at least 0");
}

TEST_CASE("an optional member's constraints bound its engaged value") {
  CHECK(decode_text<Optionals>("{}"));
  CHECK(decode_text<Optionals>(R"({"code":null,"flags":null,"percent":null})"));
  CHECK(decode_text<Optionals>(R"({"code":"ab","flags":[1],"percent":100})"));
  CHECK(rejection<Optionals>(R"({"code":"a","flags":[],"percent":101})") ==
        std::vector<std::string>{
            "violated_constraint $.percent must be at most 100",
            "violated_constraint $.flags must have at least 1 item",
            "violated_constraint $.code must have at least 2 characters"});
}

TEST_CASE("constraints apply inside vectors, nested objects, and variants") {
  CHECK(
      rejection<Table>(R"({"header":{"age":-1},"rows":[{"age":1},{"age":-2},{}]})") ==
      std::vector<std::string>{"violated_constraint $.rows[1].age must be at least 0",
                               "violated_constraint $.header.age must be at least 0"});
  CHECK(rejection<Canvas>(
            R"({"marks":[{"radius":0,"type":"circle"},)"
            R"({"text":"","type":"label"},{"radius":2,"type":"circle"}]})") ==
        std::vector<std::string>{
            "violated_constraint $.marks[0].radius must be greater than 0",
            "violated_constraint $.marks[1].text must have at least 1 character"});
}

TEST_CASE("constraint issues sit among other issues in visiting order") {
  CHECK(rejection<Ages>(R"({"at_most":"x","extra":1,"inclusive":-1,"mixed":9})") ==
        std::vector<std::string>{R"(unknown_member $ contains unknown member "extra")",
                                 "violated_constraint $.inclusive must be at least 0",
                                 "wrong_type $.at_most must be an integer",
                                 "violated_constraint $.mixed must be less than 5"});
}

TEST_CASE("constraint issues count toward max_issues") {
  std::string text{R"({"rows":[)"};
  for (std::size_t index = 0; index <= schemacpp::max_issues; ++index) {
    text.append(index == 0 ? "" : ",").append(R"({"age":-1})");
  }
  text.append("]}");
  const auto decoded = decode_text<Many>(text);
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues.size() == schemacpp::max_issues);
  CHECK(decoded.error().issues.back().path ==
        std::vector<schemacpp::PathSegment>{"rows", schemacpp::max_issues - 1, "age"});
  CHECK(decoded.error().message.ends_with(
      "$.rows[63].age must be at least 0\n"
      "further issues past the first 64 were not reported"));
}

TEST_CASE("constraints check decoded input, not the program's own values") {
  // An absent member keeps its default, which is not checked.
  const auto absent = decode_text<Counter>("{}");
  REQUIRE(absent);
  CHECK(absent->count == 0);
  CHECK(rejection<Counter>(R"({"count":0})") ==
        std::vector<std::string>{"violated_constraint $.count must be at least 1"});

  // Encoding writes the program's values as they are.
  constexpr std::string_view written =
      R"({"at_least":0,"at_most":0,"exclusive":0,"inclusive":1000,"mixed":0})";
  CHECK(schemacpp::encode(Ages{.inclusive = 1000})->text == written);
}

// The wire names of constrained types are the codec's own.
static_assert(schemacpp::keys_v<Budget>.size() == 1 &&
              schemacpp::keys_v<Budget>[0] == "max_tokens");
static_assert(schemacpp::tags_v<Mark>.size() == 2 &&
              schemacpp::tags_v<Mark>[0] == "circle" &&
              schemacpp::tags_v<Mark>[1] == "label");
static_assert(
    schemacpp::schema_v<Budget> ==
    R"({"additionalProperties":false,"properties":{"max_tokens":)"
    R"({"default":0,"maximum":4096,"minimum":1,"type":"integer"}},"required":[],)"
    R"("type":"object"})");

TEST_CASE("a renamed member's constraint issue is at its wire name") {
  const auto decoded = decode_text<Budget>(R"({"max_tokens":0})");
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues ==
        std::vector<schemacpp::Issue>{{.kind = IssueKind::violated_constraint,
                                       .path = {"max_tokens"},
                                       .reason = "must be at least 1"}});
  CHECK(decoded.error().model_message == "$.max_tokens must be at least 1");
  const auto largest = decode_text<Budget>(R"({"max_tokens":4096})");
  REQUIRE(largest);
  CHECK(largest->limit == 4096U);
}

// ---- Indirect and recursive models -------------------------------------------

// A named namespace, so the recursive types' definition names are stable.
namespace constrained {

// Constraints see through std::indirect, as the codec and the schemas do.
struct Boxed {
  [[= range{.min = 0, .max = 10}]] std::indirect<std::int32_t> level;
  [[= length{.min = 2}]] std::optional<std::indirect<std::string>> code;
  [[= range{.exclusive_max = 2.5f}]] std::indirect<float> gain;
};

// A recursive aggregate whose element schema is a "$ref", with a constraint on
// the vector of itself and one on a leaf.
struct Outline {
  [[= items{.max = 2}]] std::vector<Outline> children;
  [[= length{.min = 1}]] std::string title;
};

// Outline as a definition rather than the root.
struct Book {
  Outline contents;
  [[= range{.min = 1}]] std::int32_t edition{};
};

} // namespace constrained

// The keywords go to the owned value's schema, inside an optional's anyOf.
static_assert(schemacpp::schema_v<constrained::Boxed> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("level":{"maximum":10,"minimum":0,"type":"integer"},)"
              R"("code":{"anyOf":[{"minLength":2,"type":"string"},{"type":"null"}]},)"
              R"("gain":{"exclusiveMaximum":2.5,"type":"number"}},)"
              R"("required":["level","code","gain"],"type":"object"})");

// An item bound sits beside "items", whatever its element's schema: here the
// root's own "#".
static_assert(schemacpp::schema_v<constrained::Outline> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("children":{"items":{"$ref":"#"},"maxItems":2,"type":"array"},)"
              R"("title":{"minLength":1,"type":"string"}},)"
              R"("required":["children","title"],"type":"object"})");

// As a definition, the type carries the same keywords.
static_assert(
    schemacpp::schema_v<constrained::Book> ==
    R"({"$defs":{"constrained.Outline":{"additionalProperties":false,"properties":{)"
    R"("children":{"items":{"$ref":"#/$defs/constrained.Outline"},"maxItems":2,)"
    R"("type":"array"},"title":{"minLength":1,"type":"string"}},)"
    R"("required":["children","title"],"type":"object"}},)"
    R"("additionalProperties":false,"properties":{)"
    R"("contents":{"$ref":"#/$defs/constrained.Outline"},)"
    R"("edition":{"default":0,"minimum":1,"type":"integer"}},)"
    R"("required":["contents"],"type":"object"})");

TEST_CASE("constraints check the value an indirect owns") {
  CHECK(decode_text<constrained::Boxed>(R"({"code":null,"gain":2,"level":10})"));
  CHECK(decode_text<constrained::Boxed>(R"({"code":"ab","gain":-1,"level":0})"));
  CHECK(rejection<constrained::Boxed>(R"({"code":"a","gain":2.4999999,"level":11})") ==
        std::vector<std::string>{
            "violated_constraint $.level must be at most 10",
            "violated_constraint $.code must have at least 2 characters",
            "violated_constraint $.gain must be less than 2.5 even once rounded to "
            "single precision"});
}

TEST_CASE("constraints apply at every level of a recursive model") {
  CHECK(decode_text<constrained::Outline>(
      R"({"children":[{"children":[],"title":"b"}],"title":"a"})"));
  CHECK(rejection<constrained::Outline>(
            R"({"children":[{"children":[],"title":""},{"children":[)"
            R"({"children":[],"title":"x"},{"children":[],"title":"y"},)"
            R"({"children":[],"title":"z"}],"title":"b"}],"title":"a"})") ==
        std::vector<std::string>{
            "violated_constraint $.children[0].title must have at least 1 character",
            "violated_constraint $.children[1].children must have at most 2 items"});
  CHECK(rejection<constrained::Book>(
            R"({"contents":{"children":[],"title":""},"edition":0})") ==
        std::vector<std::string>{
            "violated_constraint $.contents.title must have at least 1 character",
            "violated_constraint $.edition must be at least 1"});
}

// ---- Rejections --------------------------------------------------------------

namespace {

struct MisappliedLength {
  [[= length{.max = 3}]] std::int32_t count{};
};

struct MisappliedRange {
  [[= range{.min = 0}]] std::optional<std::string> name;
};

// An indirect is seen through, to the type it owns.
struct MisappliedIndirect {
  [[= length{.max = 3}]] std::optional<std::indirect<std::int32_t>> count;
};

struct FixedItems {
  [[= items{.max = 2}]] std::array<bool, 2> flags{};
};

struct TooManyItems {
  [[= items{.min = 3}]] std::inplace_vector<bool, 2> flags;
};

struct Crossed {
  [[= range{.min = 5, .max = 4}]] std::int32_t value{};
};

struct CrossedExclusive {
  [[= range{.exclusive_min = 0.5, .max = 0.25}]] double value{};
};

struct EmptyIntegers {
  [[= range{.exclusive_min = 5, .exclusive_max = 6}]] std::int32_t value{};
};

struct EmptyPoint {
  [[= range{.min = 1.5, .exclusive_max = 1.5}]] double value{};
};

struct EmptyEdge {
  [[= range{.exclusive_min = 65535}]] std::uint16_t value{};
};

struct EmptyDoubles {
  [[= range{.exclusive_min = 1.0, .exclusive_max = 1.0000000000000002}]] double value{};
};

struct NegativeUnsigned {
  [[= range{.min = -1}]] std::uint32_t value{};
};

struct TooWide {
  [[= range{.max = 32768}]] std::int16_t value{};
};

struct Fractional {
  [[= range{.max = 1.5}]] std::int32_t value{};
};

struct NotAFloat {
  [[= range{.max = 0.1}]] float value{};
};

struct NotADouble {
  [[= range{.max = 9007199254740993}]] double value{};
};

struct Infinite {
  [[= range{.max = std::numeric_limits<double>::infinity()}]] double value{};
};

struct Unbounded {
  [[= range{}]] std::int32_t value{};
};

struct DoubleLower {
  [[= range{.min = 0, .exclusive_min = 0}]] std::int32_t value{};
};

struct ZeroFactor {
  [[= multiple_of{0}]] std::int32_t value{};
};

struct NegativeFactor {
  [[= multiple_of{-0.5}]] double value{};
};

struct DecimalFactor {
  [[= multiple_of{0.1}]] double value{};
};

// Both are floats, and a float is written in too few digits to be a multiple of them.
struct FineFactor {
  [[= multiple_of{0x1p-20}]] float value{};
};

struct CoarseFactor {
  [[= multiple_of{0x1p44}]] float value{};
};

struct FractionalFactor {
  [[= multiple_of{0.5}]] std::int32_t value{};
};

struct NoFactor {
  [[= multiple_of{}]] std::int32_t value{};
};

struct CrossedLength {
  [[= length{.min = 5, .max = 4}]] std::string text;
};

struct UnboundedItems {
  [[= items{}]] std::vector<std::int32_t> values;
};

struct TwoRanges {
  [[ = range{.min = 0}, = range{.max = 9} ]] std::int32_t value{};
};

struct TwoPatterns {
  [[ = pattern{"a"}, = pattern{"b"} ]] std::string text;
};

struct[[= range{.min = 0}]] RangedClass {
  std::int32_t value{};
};

// A rejection inside a nested member names the whole path.
struct HoldsCrossed {
  std::vector<Crossed> values;
};

struct Envelope {
  [[= length{.max = 64}]] schemacpp::Json payload;
};

} // namespace

static_assert(mentions(schemacpp::supported_value_diagnostic<MisappliedLength>(),
                       "MisappliedLength::count: carries schemacpp::length, which "
                       "applies to std::string members, not to int"));
static_assert(mentions(schemacpp::supported_value_diagnostic<MisappliedRange>(),
                       "MisappliedRange::name: carries schemacpp::range, which applies "
                       "to integer and floating-point members, not to std::optional<"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<MisappliedIndirect>(),
             "MisappliedIndirect::count: carries schemacpp::length, which applies "
             "to std::string members, not to std::optional<std::indirect<int"));
static_assert(mentions(schemacpp::supported_value_diagnostic<FixedItems>(),
                       "FixedItems::flags: carries schemacpp::items, which does not "
                       "apply to std::array<bool, 2>, whose size is fixed"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TooManyItems>(),
                       "min, 3, exceeds the capacity, 2"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Crossed>(),
                       "Crossed::value: carries a schemacpp::range whose min, 5, "
                       "exceeds its max, 4"));
static_assert(mentions(schemacpp::supported_value_diagnostic<CrossedExclusive>(),
                       "CrossedExclusive::value: carries a schemacpp::range whose "
                       "exclusive_min, 0.5, exceeds its max, 0.25"));
static_assert(mentions(schemacpp::supported_value_diagnostic<EmptyIntegers>(),
                       "EmptyIntegers::value: carries a schemacpp::range that no value "
                       "of int satisfies"));
static_assert(mentions(schemacpp::supported_value_diagnostic<EmptyPoint>(),
                       "EmptyPoint::value: carries a schemacpp::range that no value of "
                       "double satisfies"));
static_assert(mentions(schemacpp::supported_value_diagnostic<EmptyEdge>(),
                       "EmptyEdge::value: carries a schemacpp::range that no value of "
                       "short unsigned int satisfies"));
static_assert(mentions(schemacpp::supported_value_diagnostic<EmptyDoubles>(),
                       "EmptyDoubles::value: carries a schemacpp::range that no value "
                       "of double satisfies"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NegativeUnsigned>(),
                       "NegativeUnsigned::value: carries a schemacpp::range whose min, "
                       "-1, is outside the range of unsigned int"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<TooWide>(),
             "TooWide::value: carries a schemacpp::range whose max, 32768, is "
             "outside the range of short int"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Fractional>(),
                       "Fractional::value: carries a schemacpp::range whose max, 1.5, "
                       "is not an integer"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<NotAFloat>(),
             "NotAFloat::value: carries a schemacpp::range whose max, 0.1, is "
             "not exactly a float"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NotADouble>(),
                       "NotADouble::value: carries a schemacpp::range whose max, "
                       "9007199254740993, is not exactly a double"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Infinite>(),
                       "Infinite::value: carries a schemacpp::range whose max, "
                       "infinity, is not finite"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<Unbounded>(),
             "Unbounded::value: carries a schemacpp::range that sets no bound"));
static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleLower>(),
                       "DoubleLower::value: carries a schemacpp::range that sets both "
                       "min and exclusive_min"));
static_assert(mentions(schemacpp::supported_value_diagnostic<ZeroFactor>(),
                       "ZeroFactor::value: carries a schemacpp::multiple_of whose "
                       "value, 0, is not positive"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NegativeFactor>(),
                       "NegativeFactor::value: carries a schemacpp::multiple_of whose "
                       "value, -0.5, is not positive"));
static_assert(mentions(schemacpp::supported_value_diagnostic<DecimalFactor>(),
                       "DecimalFactor::value: carries a schemacpp::multiple_of whose "
                       "value, 0.1, is not exactly that decimal in binary"));
static_assert(mentions(schemacpp::supported_value_diagnostic<FineFactor>(),
                       "FineFactor::value: carries a schemacpp::multiple_of whose "
                       "value, 9.5367431640625E-7, has more digits than a float is "
                       "written with: it is written as 9.536743E-7, which is not a "
                       "multiple of it; use a double member"));
static_assert(mentions(schemacpp::supported_value_diagnostic<CoarseFactor>(),
                       "it is written as 17592186000000, which is not a multiple"));
static_assert(mentions(schemacpp::supported_value_diagnostic<FractionalFactor>(),
                       "FractionalFactor::value: carries a schemacpp::multiple_of "
                       "whose value, 0.5, is not an integer"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NoFactor>(),
                       "NoFactor::value: carries a schemacpp::multiple_of that sets no "
                       "value"));
static_assert(mentions(schemacpp::supported_value_diagnostic<CrossedLength>(),
                       "CrossedLength::text: carries a schemacpp::length whose min, 5, "
                       "exceeds its max, 4"));
static_assert(mentions(schemacpp::supported_value_diagnostic<UnboundedItems>(),
                       "UnboundedItems::values: carries a schemacpp::items that sets "
                       "no bound"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TwoRanges>(),
                       "TwoRanges::value: has more than one schemacpp::range "
                       "annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TwoPatterns>(),
                       "TwoPatterns::text: has more than one schemacpp::pattern "
                       "annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<RangedClass>(),
                       "RangedClass carries schemacpp::range, which applies to data "
                       "members"));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsCrossed>(),
                       "HoldsCrossed::values[].value: carries a schemacpp::range whose "
                       "min, 5, exceeds its max, 4"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Envelope>(),
                       "Envelope::payload: carries schemacpp::length, which applies "
                       "to std::string members, not to schemacpp::Json"));
// Every family checks constraints, encoding included, though it does not apply them.
static_assert(mentions(schemacpp::encodable_diagnostic<Crossed>(),
                       "does not satisfy schemacpp::Encodable: "));
static_assert(mentions(schemacpp::encodable_diagnostic<Crossed>(),
                       "Crossed::value: carries a schemacpp::range whose min, 5, "
                       "exceeds its max, 4"));
static_assert(!schemacpp::Decodable<Crossed>);
// Each family's public diagnostic gives the constraint's problem as its concept
// rejects it, and none for the constrained types these tests decode.
static_assert(!schemacpp::Encodable<Crossed>);
static_assert(
    mentions(schemacpp::decodable_diagnostic<Crossed>(),
             "does not satisfy schemacpp::Decodable: {anonymous}::Crossed::value: "
             "carries a schemacpp::range whose min, 5, exceeds its max, 4"));
static_assert(!schemacpp::ToolArguments<Crossed>);
static_assert(
    mentions(schemacpp::tool_arguments_diagnostic<Crossed>(),
             "does not satisfy schemacpp::ToolArguments: {anonymous}::Crossed::value: "
             "carries a schemacpp::range whose min, 5, exceeds its max, 4"));
static_assert(schemacpp::Decodable<Budget> &&
              schemacpp::decodable_diagnostic<Budget>().empty());
static_assert(schemacpp::ToolArguments<Budget> &&
              schemacpp::tool_arguments_diagnostic<Budget>().empty());
