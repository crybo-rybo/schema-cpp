// compact_json(): the grammar it reads, which is the parser's, and the text it
// writes, which is the input without the whitespace between tokens. The same
// function reads every schemacpp::keyword value at compile time.
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>

namespace {

using schemacpp::compact_json;
using schemacpp::is_valid_json;
using schemacpp::JsonView;
using schemacpp::max_json_depth;

// What compact_json() makes of text that is one JSON value.
constexpr bool compacts_to(const std::string_view input,
                           const std::string_view expected) {
  const auto result = compact_json(input);
  return result.has_value() && *result == expected;
}

// `depth` arrays, one inside the other.
constexpr std::string nested_arrays(const std::size_t depth) {
  return std::string(depth, '[') + std::string(depth, ']');
}

constexpr std::string nested_objects(const std::size_t depth) {
  std::string text{};
  for (std::size_t level = 0; level < depth; ++level) {
    text += R"({ "k" : )";
  }
  text += "0";
  for (std::size_t level = 0; level < depth; ++level) {
    text += " }";
  }
  return text;
}

constexpr std::string compact_nested_objects(const std::size_t depth) {
  std::string text{};
  for (std::size_t level = 0; level < depth; ++level) {
    text += R"({"k":)";
  }
  text += "0";
  text.append(depth, '}');
  return text;
}

static_assert(compacts_to("null", "null"));
static_assert(compacts_to(" true\n", "true"));
static_assert(compacts_to("\tfalse ", "false"));
static_assert(compacts_to("0", "0"));
static_assert(compacts_to("-0", "-0"));
static_assert(compacts_to("-12.50e+3", "-12.50e+3"));
static_assert(compacts_to("1E-7", "1E-7"));
static_assert(compacts_to(R"("")", R"("")"));
static_assert(compacts_to(R"(" a  b ")", R"(" a  b ")"));
static_assert(compacts_to(R"("\"\\\/\b\f\n\r\t\u00e9\uD83D\uDE00")",
                          R"("\"\\\/\b\f\n\r\t\u00e9\uD83D\uDE00")"));
static_assert(compacts_to(" \"caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80\" ",
                          "\"caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80\""));
static_assert(compacts_to("[ ]", "[]"));
static_assert(compacts_to("{ }", "{}"));
static_assert(compacts_to(" [ 1 , [ 2 , 3 ] , { \"a\" : [ ] } ] ",
                          R"([1,[2,3],{"a":[]}])"));
// Neither sorted nor merged, and no number respelled: the value is the
// author's text.
static_assert(compacts_to(" { \"z\" : 1.0 , \"a\" : [ 1e3 , -0 , 2.50 ] , \"z\" : 2 } ",
                          R"({"z":1.0,"a":[1e3,-0,2.50],"z":2})"));
static_assert(compacts_to(" 9007199254740993 ", "9007199254740993"));
// The largest double and the smallest, and the last decimals that round to them.
static_assert(compacts_to("1.7976931348623157e308", "1.7976931348623157e308"));
static_assert(compacts_to("1.7976931348623158e308", "1.7976931348623158e308"));
static_assert(compacts_to("5e-324", "5e-324"));
static_assert(compacts_to("2.5e-324", "2.5e-324"));
static_assert(compacts_to("0e999999999999", "0e999999999999"));
static_assert(compacts_to("0.000e-999999999999", "0.000e-999999999999"));
static_assert(compacts_to("123456789012345678901234567890",
                          "123456789012345678901234567890"));
static_assert(compacts_to(nested_arrays(8), nested_arrays(8)));

// Text that is one JSON value, and text that is not, for whatever reason the
// parser rejects it.
inline constexpr std::array<std::string_view, 44> valid_values{
    "null",
    "true",
    "false",
    "0",
    "-0",
    "7",
    "-12.50e+3",
    "1E-7",
    "0.0",
    "1e3",
    "2.50",
    "9007199254740993",
    "1.7976931348623157e308",
    "1.7976931348623158e308",
    "5e-324",
    "2.5e-324",
    "9.9e307",
    "1e308",
    "1e-322",
    "3e-324",
    "0.0000000001e318",
    "100000000000e-334",
    "0e999999999999",
    "0.000e-999999999999",
    "123456789012345678901234567890",
    R"("")",
    R"("text")",
    R"( "hello  world" )",
    R"("\"\\\/\b\f\n\r\t\u00e9\uD83D\uDE00\u0000")",
    "\"\xC3\xA9\xF0\x9F\x98\x80\"",
    "\"\x7F\"",
    "[]",
    "{}",
    "[[[[]]]]",
    R"([1,"two",null,true,{"three":3}])",
    R"( [ 1 , "two" , null , true , { "b" : 2 , "a" : 1 } ] )",
    R"({"a":{"b":{"c":[]}}})",
    R"({"b":1,"a":2,"b":3})",
    R"( { "dup" : 1 , "dup" : 2.50 , "nested" : [ ] } )",
    " \t\r\n[ 1 , 2 ]\n",
    " \r\n\t { \"k\" : \"v\" } \t\r\n ",
    R"({ "key" : "value" })",
    R"({"":0})",
    "\t42\n",
};

inline constexpr std::array<std::string_view, 72> invalid_values{
    "",
    " ",
    " \t\r\n ",
    "nul",
    "nulll",
    "True",
    "tru e",
    "undefined",
    "NaN",
    "Infinity",
    "+1",
    "-",
    "01",
    "-01",
    "1.",
    ".5",
    "1.e3",
    "1e",
    "1e+",
    "0x10",
    "1 2",
    "true false",
    "{}{}",
    "[1] trailing",
    std::string_view{"1\0", 2},
    "1,",
    "1e999",
    "-1e999",
    "1.7976931348623159e308",
    "1e-999",
    "1e309",
    "1e-324",
    "9e99999999999999999999",
    "9e-99999999999999999999",
    "2.4703282292062327e-324",
    "0.1e-999999999999",
    "'text'",
    "\"open",
    "\"\\\"",
    R"("\x41")",
    R"("\u12")",
    R"("\u12G4")",
    R"("\uD83D")",
    R"("\uD83Dx")",
    R"("\uD83D\u0041")",
    R"("\uDE00")",
    R"("\uDE00\uD83D")",
    "\"line\nbreak\"",
    "\"tab\there\"",
    std::string_view{"\"a\0b\"", 5},
    "\"ctrl\x1f\"",
    "\"\xC3\"",
    "\"\xFF\"",
    "\"\xED\xA0\x80\"",
    "\xEF\xBB\xBFnull",
    "[",
    "]",
    "[1,]",
    "[,1]",
    "[1 2]",
    "[1}",
    "{",
    R"({"a"})",
    R"({"a":})",
    R"({"a":1,})",
    R"({a:1})",
    R"({1:1})",
    R"({"a":1 "b":2})",
    R"({"a":1}{})",
    "\"\xC0\xAF\"",
    "\"\xF4\x90\x80\x80\"",
    "\"\xE2\x82\"",
};

template <std::size_t Count>
constexpr bool all_compact(const std::array<std::string_view, Count>& texts,
                           const bool expected) {
  for (const auto text : texts) {
    if (compact_json(text).has_value() != expected) {
      return false;
    }
  }
  return true;
}

static_assert(all_compact(valid_values, true));
static_assert(all_compact(invalid_values, false));

} // namespace

TEST_CASE("compact_json removes whitespace between tokens across all JSON forms") {
  CHECK(compact_json(" \t\r\n null \r\n\t ") == "null");
  CHECK(compact_json("\t true \n") == "true");
  CHECK(compact_json("\r\n false ") == "false");
  CHECK(compact_json(" [ \n\t ] ") == "[]");
  CHECK(compact_json(" { \r\n\t } ") == "{}");
  CHECK(compact_json(
            "{\n  \"items\" : [\r\n    1 ,\t 2 ,\n    { \"nested\" : [ ] }\n  ]\n}") ==
        R"({"items":[1,2,{"nested":[]}]})");
}

TEST_CASE("compact_json preserves string whitespace, escapes, and UTF-8 verbatim") {
  constexpr std::string_view input =
      " { \"escaped\" : \" a \\t\\n \\\" \\\\ \\/ \\b\\f\\r \\u0041 \\uD83D\\uDE00 \" "
      ", "
      "\"utf8\" : \" caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80 \" , "
      "\"del\" : \"\x7F\" , \"empty\" : \"\" } ";
  constexpr std::string_view expected =
      "{\"escaped\":\" a \\t\\n \\\" \\\\ \\/ \\b\\f\\r \\u0041 \\uD83D\\uDE00 \","
      "\"utf8\":\" caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80 \","
      "\"del\":\"\x7F\",\"empty\":\"\"}";

  const auto compacted = compact_json(input);
  REQUIRE(compacted);
  CHECK(*compacted == expected);
  // Idempotent on already-compact input.
  CHECK(compact_json(*compacted) == *compacted);
}

TEST_CASE(
    "compact_json agrees with JsonView::parse and is_valid_json on valid inputs") {
  for (const std::string_view input : valid_values) {
    CAPTURE(input);
    CHECK(is_valid_json(input));
    const auto compacted = compact_json(input);
    REQUIRE(compacted);
    CHECK(is_valid_json(*compacted));
    const auto parsed_input = JsonView::parse(input);
    const auto parsed_compacted = JsonView::parse(*compacted);
    REQUIRE(parsed_input);
    REQUIRE(parsed_compacted);
    CHECK(parsed_compacted->to_json().text == parsed_input->to_json().text);
    CHECK(compact_json(*compacted) == *compacted);
  }
}

TEST_CASE("compact_json rejects invalid JSON and matches is_valid_json") {
  for (const std::string_view input : invalid_values) {
    CAPTURE(input);
    CHECK_FALSE(is_valid_json(input));
    CHECK_FALSE(JsonView::parse(input));
    CHECK_FALSE(compact_json(input).has_value());
  }
}

TEST_CASE("compact_json enforces max_json_depth") {
  const auto max_arrays = nested_arrays(max_json_depth);
  CHECK(is_valid_json(max_arrays));
  CHECK(compact_json(max_arrays) == max_arrays);

  const auto too_deep_arrays = nested_arrays(max_json_depth + 1);
  CHECK_FALSE(is_valid_json(too_deep_arrays));
  CHECK_FALSE(compact_json(too_deep_arrays).has_value());

  const auto max_objects = nested_objects(max_json_depth);
  CHECK(is_valid_json(max_objects));
  CHECK(compact_json(max_objects) == compact_nested_objects(max_json_depth));

  const auto too_deep_objects = nested_objects(max_json_depth + 1);
  CHECK_FALSE(is_valid_json(too_deep_objects));
  CHECK_FALSE(compact_json(too_deep_objects).has_value());
}
