// What the JSON core accepts, seen from outside it: the public JsonView and the
// text operations in <schemacpp/detail/json_text.hpp> that the reflected codec
// calls are thin layers over the core's document (src/json/document.hpp), which
// json_fixture_tests.cpp holds to the golden fixtures. So every entry point must
// give the document's verdict and write the document's canonical text, checked
// here on a table of adversarial documents named by shape and a handful of
// representative ones.

#include "json/document.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <schemacpp/detail/json_scanner.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>

namespace {

using schemacpp::JsonView;
namespace json = schemacpp::detail::json;
namespace core = schemacpp::detail;

// Every entry point's verdict on `input`, each checked against the document's.
[[nodiscard]] bool core_accepts(const std::string_view input) {
  const auto document = json::parse(input);
  core::json_input scratch;
  const auto borrowed = scratch.parse(input);
  REQUIRE(borrowed.has_value() == document.has_value());
  const auto viewed = JsonView::parse(schemacpp::Json{.text = std::string{input}});
  const auto compacted = schemacpp::compact_json(input);
  std::string appended{};
  const bool canonicalized =
      core::append_canonical_json(appended, input) == core::json_validity::valid;
  REQUIRE(schemacpp::is_valid_json(input) == document.has_value());
  REQUIRE(compacted.has_value() == document.has_value());
  REQUIRE((core::check_json(input) == core::json_validity::valid) ==
          document.has_value());
  core::json_scanner scanner{input};
  std::string_view scanned_raw{};
  const bool scanned = scanner.consume_raw_value(scanned_raw) && scanner.finish();
  REQUIRE(scanned == document.has_value());
  REQUIRE(viewed.has_value() == document.has_value());
  REQUIRE(canonicalized == document.has_value());
  if (!document) {
    // The whole error: the document's rejection, for the host and the model.
    const auto error = json::describe(input, document.error());
    CHECK(borrowed.error().description == error.description);
    CHECK(borrowed.error().location == error.location);
    CHECK(borrowed.error().kind == error.kind);
    CHECK(viewed.error().message == "JSON text is not valid: " + error.description);
    CHECK(viewed.error().location == error.location);
    CHECK(viewed.error().json_error == error.kind);
    CHECK(viewed.error().model_message == viewed.error().message);
    CHECK(viewed.error().issues.empty());
    CHECK(appended.empty());
    return false;
  }
  const auto written = json::write(*document);
  CHECK(borrowed->to_json().text == written);
  CHECK(viewed->to_json().text == written);
  CHECK(appended == written);
  const auto reparsed = JsonView::parse(*compacted);
  REQUIRE(reparsed);
  CHECK(reparsed->to_json().text == written);
  return true;
}

struct Adversarial {
  std::string_view name{};
  std::string_view text{};
  bool accepted{};
};

} // namespace

TEST_CASE("the JSON core rejects every shape of incomplete document") {
  static constexpr Adversarial cases[] = {
      // Truncation: the buffer stops mid-value.
      {"truncated object", R"({"a":1)", false},
      {"truncated nested object", R"({"error":{"type":"not_found_error")", false},
      {"truncated array", R"([1,2)", false},
      {"key with no value", R"({"a")", false},
      {"key with colon and no value", R"({"a":)", false},
      {"truncated string", R"("abc)", false},
      {"truncated literal", "tru", false},
      {"truncated fraction", "1.", false},
      {"truncated exponent", "1e", false},
      {"truncated escape", R"("ab\)", false},
      {"truncated unicode escape", R"("\u12)", false},
      {"unclosed nesting", "[[[[1]]]", false},
      {"truncated deep value", R"({"a":[1,{"b":"x)", false},
      {"open brace only", "{", false},
      // Nothing at all.
      {"empty input", "", false},
      {"whitespace only", "   ", false},
      {"newline only", "\n\t\r ", false},
      // Trailing bytes after a complete value.
      {"trailing garbage", R"({"a":1} x)", false},
      {"second document", R"({"a":1}{"b":2})", false},
      {"number then junk", "123abc", false},
      {"literal then junk", "trueX", false},
      {"trailing comment", R"({"a":1} // note)", false},
      {"embedded comment", "{\"a\":1 /*note*/}", false},
      {"trailing NUL byte", std::string_view{"{\"a\":1}\0", 8}, false},
      // Malformed JSON the read itself rejects.
      {"array trailing comma", "[1,2,]", false},
      {"object trailing comma", R"({"a":1,})", false},
      {"close brace only", "}", false},
      {"colon only", ":", false},
      {"NaN literal", "NaN", false},
      {"leading zero", "01", false},
      {"leading plus", "+1", false},
      {"single quoted string", "'a'", false},
      {"unescaped control character", std::string_view{"\"a\x01\x62\"", 5}, false},
      // Invalid Unicode, in a value or a key.
      {"invalid UTF-8 in a string", "\"\xff\xfe\"", false},
      {"invalid UTF-8 in a key", "{\"\xff\":1}", false},
      {"lone surrogate escape", R"("\ud800")", false},
      // Complete documents, including the ones that differ from the above by one byte.
      {"complete object", R"({"a":1})", true},
      {"complete nested object", R"({"error":{"type":"not_found_error"}})", true},
      {"complete array", "[1,2]", true},
      {"closed nesting", "[[[[1]]]]", true},
      {"trailing space", R"({"a":1} )", true},
      {"trailing newline", "{\"a\":1}\n", true},
      {"leading whitespace", "  {\"a\":1}", true},
      {"bare number", "123", true},
      // Numbers the grammar allows but a double cannot hold.
      {"overflowing number", "1e400", false},
      {"overflowing negative number", "-1e400", false},
      {"nonzero number that rounds to zero", "1e-400", false},
      {"number below half the smallest subnormal", "2e-324", false},
      {"smallest subnormal", "5e-324", true},
      {"zero with a huge negative exponent", "0e-400", true},
      {"bare number with space", "123 ", true},
      {"bare true", "true", true},
      {"bare null", "null", true},
      {"bare string", R"("abc")", true},
      {"empty object", "{}", true},
      {"empty array", "[]", true},
  };

  for (const auto& adversarial : cases) {
    INFO(adversarial.name);
    CHECK(core_accepts(adversarial.text) == adversarial.accepted);
  }
}

TEST_CASE("the JSON core bounds malformed non-null-terminated input") {
  // A lone brace in a buffer with no terminator after it: the read must stop at
  // the view's end rather than look for a NUL.
  constexpr std::array input{'{'};
  const auto text = std::string_view{input.data(), input.size()};
  CHECK_FALSE(schemacpp::is_valid_json(text));
  CHECK_FALSE(core_accepts(text));
}

TEST_CASE("the JSON core keeps the last of duplicate object keys") {
  // src/json/document.hpp: the last occurrence wins, at every nesting level.
  auto document = JsonView::parse(schemacpp::Json{.text = R"({"a":1,"a":2})"});
  REQUIRE(document);
  REQUIRE(document->size() == 1);
  CHECK(document->find("a")->unsigned_integer() == 2U);

  auto nested = JsonView::parse(schemacpp::Json{.text = R"({"o":{"k":1,"k":2}})"});
  REQUIRE(nested);
  REQUIRE(nested->find("o")->size() == 1);
  CHECK(nested->find("o")->find("k")->unsigned_integer() == 2U);
}

TEST_CASE("duplicate rejection compares decoded keys within each object") {
  constexpr schemacpp::JsonParseOptions unique{.reject_duplicate_keys = true};
  for (const std::string_view text : {
           R"({"count":0,"\u0063ount":2})",
           R"({"z":0,"a":1,"z":2,"a":3,"z":4})",
           R"({"":{"":{},"":[]}})",
           R"([{"a":0},{"outer":[{"b":1,"b":2}]}])",
           R"({"\"\\":1,"\u0022\u005c":2})",
           R"({"\ud83d\ude00":1,"😀":2})",
           R"({"\u0000":1,"\u0000":2})",
       }) {
    CAPTURE(text);
    CHECK(schemacpp::is_valid_json(text));
    CHECK(schemacpp::compact_json(text) == text);
    const auto parsed = JsonView::parse(text);
    REQUIRE(parsed);
    CHECK(parsed->source() == text);
    CHECK(JsonView::parse(parsed->to_json(), unique));
    const auto rejected = JsonView::parse(text, unique);
    REQUIRE_FALSE(rejected);
    CHECK(rejected.error().issues.empty());
    CHECK(rejected.error().json_error == schemacpp::JsonErrorKind::duplicate_key);
    CHECK(rejected.error().model_message == rejected.error().message);
    CHECK(rejected.error().message.contains("duplicate key"));
  }
  CHECK(JsonView::parse(R"([{"a":1},{"\u0061":2},{"a":{"a":0}}])", unique));
  CHECK(JsonView::parse(R"({"a":1,"A":2,"":0})", unique));
}

TEST_CASE("the first repetition in an object points to its second opening quote") {
  constexpr schemacpp::JsonParseOptions unique{.reject_duplicate_keys = true};
  const schemacpp::Json text{.text = " \n"
                                     R"({"z":1,"a":"é", "\u007a":2,"a":3,"z":4})"};
  const auto parsed = JsonView::parse(text);
  REQUIRE(parsed);
  CHECK(parsed->to_json().text == R"({"a":3,"z":4})");
  const auto rejected = JsonView::parse(text, unique);
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().location == schemacpp::JsonLocation{19, 2, 17});
  CHECK(rejected.error().json_error == schemacpp::JsonErrorKind::duplicate_key);
  CHECK(rejected.error().message ==
        R"(JSON text is not valid: duplicate key "z" at line 2, column 17)");
  const auto broken = JsonView::parse(R"({"x":0,"x":1}?)", unique);
  REQUIRE_FALSE(broken);
  CHECK(broken.error().json_error == schemacpp::JsonErrorKind::trailing_text);
  CHECK(broken.error().message == JsonView::parse(R"({"x":0,"x":1}?)").error().message);
}

TEST_CASE("every entry point writes the core's canonical text") {
  // One input per canonical-form rule; core_accepts compares every entry point's
  // output with the document writer's.
  for (const std::string_view input : {
           R"( { "b" : 1 , "a" : [ 2 , { "d" : 3 , "c" : 4 } ] , "a" : null } )",
           "[1.0,-0,1e2,0.00001,1.5e16,18446744073709551615,-9223372036854775808]",
           R"({"\u0041\u00e9\ud83d\ude00":"\/\u001f\b\t"})",
           R"("\u0000")",
           "true",
       }) {
    INFO(input);
    CHECK(core_accepts(input));
  }
}

TEST_CASE("canonical numbers are spelled positionally or with an uppercase E") {
  CHECK(schemacpp::format_json_number(1.0) == "1");
  CHECK(schemacpp::format_json_number(-0.0) == "-0");
  CHECK(schemacpp::format_json_number(1234.5) == "1234.5");
  CHECK(schemacpp::format_json_number(0.0001) == "0.0001");
  CHECK(schemacpp::format_json_number(1e-7) == "1E-7");
  CHECK(schemacpp::format_json_number(1e15) == "1000000000000000");
  CHECK(schemacpp::format_json_number(1e16) == "1E16");
  CHECK(schemacpp::format_json_number(1.5e300) == "1.5E300");
  // JSON has no spelling for a non-finite number.
  CHECK(schemacpp::format_json_number(std::numeric_limits<double>::infinity()) ==
        "null");
  CHECK(schemacpp::format_json_number(-std::numeric_limits<double>::infinity()) ==
        "null");
  CHECK(schemacpp::format_json_number(std::numeric_limits<double>::quiet_NaN()) ==
        "null");

  // The codec's in-place form appends the same text.
  std::string text{"["};
  core::append_canonical_json_number(text, 1e-7);
  CHECK(text == "[1E-7");
}

TEST_CASE("a formatted number is the spelling the canonical writer gives it") {
  for (const double value :
       {0.1, -2.5, 1e21, 123456789.125, 5e-324, 1.7976931348623157e308}) {
    const auto text = schemacpp::format_json_number(value);
    INFO(text);
    const auto parsed = JsonView::parse(schemacpp::Json{.text = text});
    REQUIRE(parsed);
    CHECK(parsed->number() == value);
    CHECK(parsed->to_json().text == text);
  }
}

TEST_CASE("canonical append keeps keys and strings alive when reading its own buffer") {
  const std::string payload = R"({"b":"a long unescaped string","a":1.00})";
  const std::string canonical = R"({"a":1,"b":"a long unescaped string"})";
  std::string output = "prefix" + payload;
  CHECK(core::append_canonical_json(output, std::string_view{output}.substr(6)) ==
        core::json_validity::valid);
  CHECK(output == "prefix" + payload + canonical);
  output = payload;
  CHECK(core::append_canonical_json(output, output, schemacpp::max_json_depth) ==
        core::json_validity::too_deep);
  CHECK(output == payload);
}

TEST_CASE("appending canonical JSON leaves the output alone on a rejection") {
  using core::json_validity;
  std::string output{"prefix:"};
  CHECK(core::append_canonical_json(output, R"( { "b" : 1.0 , "a" : [ ] } )") ==
        json_validity::valid);
  CHECK(output == R"(prefix:{"a":[],"b":1})");
  CHECK(core::append_canonical_json(output, R"({"a":1} 2)") == json_validity::invalid);
  CHECK(core::append_canonical_json(output, "") == json_validity::invalid);
  CHECK(core::append_canonical_json(output, "[[0]]", schemacpp::max_json_depth - 1) ==
        json_validity::too_deep);
  CHECK(output == R"(prefix:{"a":[],"b":1})");
}

namespace {

[[nodiscard]] std::string nested_arrays(const std::size_t depth) {
  return std::string(depth, '[') + "0" + std::string(depth, ']');
}

} // namespace

TEST_CASE("text is checked as it stands inside open arrays and objects") {
  using core::json_validity;
  constexpr auto limit = schemacpp::max_json_depth;
  CHECK(core::check_json("0", limit) == json_validity::valid);
  CHECK(core::check_json(R"("[")", limit) == json_validity::valid);
  CHECK(core::check_json("[]", limit) == json_validity::too_deep);
  CHECK(core::check_json("{}", limit) == json_validity::too_deep);
  CHECK(core::check_json("[]", limit - 1) == json_validity::valid);
  CHECK(core::check_json(R"({"a":[]})", limit - 1) == json_validity::too_deep);

  for (const std::size_t depth : {0UZ, 1UZ, 17UZ, limit - 1, limit}) {
    CAPTURE(depth);
    CHECK(core::check_json(nested_arrays(limit - depth), depth) ==
          json_validity::valid);
    CHECK(core::check_json(nested_arrays(limit - depth + 1), depth) ==
          json_validity::too_deep);
    // Text that breaks a rule before it nests too deep is invalid, not too deep.
    CHECK(core::check_json("1 " + nested_arrays(limit + 1), depth) ==
          json_validity::invalid);
  }
  // Standing at depth zero is the plain check.
  CHECK(core::check_json(nested_arrays(limit + 1)) == json_validity::too_deep);
  CHECK_FALSE(schemacpp::is_valid_json(nested_arrays(limit + 1)));
}

TEST_CASE("canonical JSON is measured as it is written") {
  using core::json_validity;
  constexpr auto limit = schemacpp::max_json_depth;
  for (const std::size_t depth : {0UZ, 1UZ, 17UZ, limit - 1, limit}) {
    CAPTURE(depth);
    std::string output{};
    CHECK(core::append_canonical_json(output, nested_arrays(limit - depth), depth) ==
          json_validity::valid);
    CHECK(output == nested_arrays(limit - depth));
    output.clear();
    // One level more is too deep where it stands, unless it is too deep alone,
    // which is not JSON at all.
    CHECK(
        core::append_canonical_json(output, nested_arrays(limit - depth + 1), depth) ==
        (depth == 0 ? json_validity::invalid : json_validity::too_deep));
    CHECK(output.empty());
  }

  // The earlier `x` nests as deep as the parser allows. Canonical text keeps
  // only the later one, so it fits where the text itself would not.
  const auto duplicate = R"({"x":)" + nested_arrays(limit - 1) + R"(,"x":[0]})";
  REQUIRE(core::check_json(duplicate) == json_validity::valid);
  CHECK(core::check_json(duplicate, 1) == json_validity::too_deep);
  std::string output{};
  CHECK(core::append_canonical_json(output, duplicate, limit - 2) ==
        json_validity::valid);
  CHECK(output == R"({"x":[0]})");
  CHECK(core::append_canonical_json(output, duplicate, limit - 1) ==
        json_validity::too_deep);
  CHECK(output == R"({"x":[0]})");
}

TEST_CASE("a document knows how deep it nests") {
  const auto nesting = [](const std::string_view text) {
    const auto document = json::parse(text);
    REQUIRE(document);
    return json::nesting(*document);
  };
  CHECK(nesting("0") == 0);
  CHECK(nesting(R"("[[]]")") == 0);
  CHECK(nesting("[]") == 1);
  CHECK(nesting("{}") == 1);
  CHECK(nesting(R"([1,{"a":[2,[3]],"b":{}},[]])") == 4);
  CHECK(nesting(R"({"a":[[[0]]],"a":0})") == 1);
  CHECK(nesting(nested_arrays(schemacpp::max_json_depth)) == schemacpp::max_json_depth);
}

namespace {

// Whether the parser accepts `bytes` as the content of a string. The bytes are
// never a quote, a backslash, or a control character here.
[[nodiscard]] bool parser_accepts_string(const std::string_view bytes) {
  return schemacpp::is_valid_json('"' + std::string{bytes} + '"');
}

// Every writer of a string must refuse exactly what the parser refuses in one.
void check_utf8_verdicts(const std::string_view bytes) {
  const bool accepted = parser_accepts_string(bytes);
  std::string output{"prefix:"};
  const bool appended = core::append_utf8_json_string(output, bytes);
  if (schemacpp::is_valid_utf8(bytes) != accepted || appended != accepted ||
      output != (accepted ? "prefix:" + schemacpp::escape_json_string(bytes)
                          : std::string{"prefix:"})) {
    CAPTURE(bytes, accepted, appended, output);
    FAIL_CHECK("a string writer disagrees with the parser about UTF-8");
  }
}

inline constexpr std::array<std::string_view, 17> valid_utf8_samples{
    "",
    "plain ASCII",
    "\"quoted\" \\ 'single'",
    "\x01\x08\t\n\r\x1F\x7F",
    std::string_view{"\0", 1},
    std::string_view{"a\0\"b\n\x1F", 6},
    "\xC2\x80",         // U+0080 (first 2-byte)
    "\xDF\xBF",         // U+07FF (last 2-byte)
    "\xE0\xA0\x80",     // U+0800 (first 3-byte)
    "\xED\x9F\xBF",     // U+D7FF (last before surrogates)
    "\xEE\x80\x80",     // U+E000 (first after surrogates)
    "\xEF\xBF\xBF",     // U+FFFF (last 3-byte)
    "\xF0\x90\x80\x80", // U+10000 (first 4-byte)
    "\xF4\x8F\xBF\xBF", // U+10FFFF (last Unicode scalar)
    "caf\xC3\xA9",      // 2-byte in ASCII
    "\xE2\x82\xAC",     // 3-byte euro sign
    "\xF0\x9F\x98\x80", // 4-byte emoji
};

inline constexpr std::array<std::string_view, 30> invalid_utf8_samples{
    // Overlong 2-, 3-, and 4-byte encodings.
    "\xC0\x80",
    "\xC0\xAF",
    "\xC1\xBF",
    "\xE0\x80\x80",
    "\xE0\x9F\xBF",
    "\xF0\x80\x80\x80",
    "\xF0\x8F\xBF\xBF",
    // Truncated sequences at end of input and before ASCII.
    "\xC2",
    "\xC2"
    "a",
    "\xE0",
    "\xE0\xA0",
    "\xE2\x82",
    "\xE2\x82"
    "a",
    "\xF0",
    "\xF0\x90",
    "\xF0\x90\x80",
    "\xF0\x9F\x98"
    "a",
    // Stray continuation bytes.
    "\x80",
    "\xBF",
    "a\x80"
    "b",
    "\xC2\x80\x80",
    // Invalid lead bytes.
    "\xC0",
    "\xC1",
    "\xF5\x80\x80\x80",
    "\xF8\x88\x80\x80\x80",
    "\xFE",
    "\xFF",
    // Encoded UTF-16 surrogates (U+D800..U+DFFF).
    "\xED\xA0\x80",
    "\xED\xBF\xBF",
    // Code points above U+10FFFF.
    "\xF4\x90\x80\x80",
};

template <std::size_t Count>
constexpr bool all_utf8(const std::array<std::string_view, Count>& samples,
                        const bool expected) noexcept {
  for (const std::string_view sample : samples) {
    if (schemacpp::is_valid_utf8(sample) != expected) {
      return false;
    }
  }
  return true;
}

static_assert(noexcept(schemacpp::is_valid_utf8(std::string_view{})));
static_assert(all_utf8(valid_utf8_samples, true));
static_assert(all_utf8(invalid_utf8_samples, false));
static_assert(!schemacpp::is_valid_utf8("\xED\xAF\xBF")); // U+DBFF
static_assert(!schemacpp::is_valid_utf8("\xED\xB0\x80")); // U+DC00
static_assert(!schemacpp::is_valid_utf8("\xF4\xBF\xBF\xBF"));

} // namespace

TEST_CASE("is_valid_utf8 checks raw UTF-8 bytes without requiring JSON grammar") {
  for (const std::string_view sample : valid_utf8_samples) {
    CAPTURE(sample);
    CHECK(schemacpp::is_valid_utf8(sample));
  }
  for (const std::string_view sample : invalid_utf8_samples) {
    CAPTURE(sample);
    CHECK_FALSE(schemacpp::is_valid_utf8(sample));
  }
  // Valid UTF-8 text is not necessarily a valid JSON document.
  for (const std::string_view raw :
       {std::string_view{""}, std::string_view{"hello"},
        std::string_view{"\"unterminated"}, std::string_view{"\x01\t\n"},
        std::string_view{"a\0b", 3}}) {
    CAPTURE(raw);
    CHECK(schemacpp::is_valid_utf8(raw));
    CHECK_FALSE(schemacpp::is_valid_json(raw));
  }
  // A non-null-terminated buffer stops at the view's end.
  constexpr std::array truncated{'\xC3'};
  CHECK_FALSE(schemacpp::is_valid_utf8({truncated.data(), truncated.size()}));
  constexpr std::array valid{'\xC3', '\xA9'};
  CHECK(schemacpp::is_valid_utf8({valid.data(), valid.size()}));
}

TEST_CASE("a string is written only when the parser would read it back") {
  std::string output{};
  REQUIRE(core::append_utf8_json_string(output,
                                        "a\"b\\c\n\x01 caf\xc3\xa9 \xf0\x9f\x98\x80"));
  CHECK(output == "\"a\\\"b\\\\c\\n\\u0001 caf\xc3\xa9 \xf0\x9f\x98\x80\"");
  const auto read_back = JsonView::parse(output);
  REQUIRE(read_back);
  CHECK(read_back->string() == "a\"b\\c\n\x01 caf\xc3\xa9 \xf0\x9f\x98\x80");

  // Every lead byte with every second byte, and with each boundary of Unicode's
  // Table 3-7 as its second, third, and fourth bytes.
  constexpr std::string_view bounds{"\x7f\x80\x8f\x90\x9f\xa0\xbf\xc0\xff", 9};
  for (int lead = 0x80; lead <= 0xFF; ++lead) {
    const std::string first(1, static_cast<char>(lead));
    check_utf8_verdicts(first);
    for (int second = 0x20; second <= 0xFF; ++second) {
      if (second != '"' && second != '\\') {
        check_utf8_verdicts(first + static_cast<char>(second));
      }
    }
    for (const char second : bounds) {
      for (const char third : bounds) {
        check_utf8_verdicts(first + second + third);
        for (const char fourth : bounds) {
          check_utf8_verdicts(first + second + third + fourth);
        }
      }
    }
  }

  // The word-at-a-time scan must not skip a sequence at any offset, nor read a
  // sequence that the text ends inside as whole.
  for (const std::string_view sequence :
       {"\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80", "\xff", "\xc3", "\xe2\x82",
        "\xf0\x9f\x98", "\xed\xa0\x80", "\xc0\x80"}) {
    for (std::size_t before = 0; before <= 17; ++before) {
      for (std::size_t after = 0; after <= 9; ++after) {
        check_utf8_verdicts(std::string(before, 'a') + std::string{sequence} +
                            std::string(after, 'b'));
      }
    }
  }
}

namespace {

// Walks `view` and `node` together: the node must read, at every value under
// it, what the view reads there.
void check_same_value(const JsonView& view, const core::json_node node) {
  REQUIRE(node);
  REQUIRE(node.kind() == view.kind());
  CHECK(node.boolean() == view.boolean());
  CHECK(node.signed_integer() == view.signed_integer());
  CHECK(node.unsigned_integer() == view.unsigned_integer());
  CHECK(node.number() == view.number());
  CHECK(node.string() == view.string());
  CHECK(node.source() == view.source());
  CHECK(node.to_json().text == view.to_json().text);
  REQUIRE(node.size() == view.size());
  for (std::size_t index = 0; index < view.size(); ++index) {
    if (view.kind() == schemacpp::JsonKind::array) {
      check_same_value(*view.at(index), node.at(index));
    } else {
      const auto key = *view.key_at(index);
      REQUIRE(node.key_at(index) == key);
      check_same_value(*view.find(key), node.find(key));
    }
  }
}

} // namespace

TEST_CASE("a borrowed node reads what its view reads") {
  for (const std::string_view text : {
           "null",
           "true",
           "-7",
           "18446744073709551615",
           "-0",
           "1.5e300",
           R"("text with \"escapes\" and caf\u00e9")",
           "[]",
           "{}",
           R"([1,[2,[3,{"deep":[null,false]}]],"x"])",
           R"({"b":{"z":1,"a":[true,{"k":"v"}]},"a":-2.5,"dup":1,"dup":{"kept":[]}})",
           R"( { "b" : 1.50 , "a" : "\u0041" , "dup" : 1 , "dup" : 2.00 } )",
       }) {
    CAPTURE(text);
    const auto view = JsonView::parse(text);
    REQUIRE(view);
    check_same_value(*view, core::json_node{*view});
    core::json_input scratch;
    const auto borrowed = scratch.parse(text);
    REQUIRE(borrowed);
    check_same_value(*view, *borrowed);
    CHECK(borrowed->source().data() == text.data() + text.find_first_not_of(' '));
  }
}

TEST_CASE("borrowed input keeps object, array and sort stacks intact across spills") {
  std::string object{"{"};
  for (int index = 80; index > 0; --index) {
    object += '"' + std::to_string(index) + R"(":[1,2,3],)";
  }
  object += R"("\u0031":"last\nvalue"})";
  std::string input = "[";
  for (int index = 0; index < 128; ++index) {
    input += R"({"key":0},)";
  }
  input += object + ']';
  const auto view = JsonView::parse(input);
  REQUIRE(view);
  core::json_input scratch;
  const auto borrowed = scratch.parse(input);
  REQUIRE(borrowed);
  check_same_value(*view, *borrowed);
  const auto duplicate = borrowed->duplicate_error();
  REQUIRE(duplicate);
  CHECK(duplicate->location.offset == input.find(R"("\u0031")"));
}

TEST_CASE("a borrowed node finds no value where its view finds none") {
  const auto view = JsonView::parse(R"({"a":[1,2],"b":"text"})");
  REQUIRE(view);
  const core::json_node node{*view};
  CHECK_FALSE(node.find("c"));
  CHECK_FALSE(node.find(""));
  CHECK_FALSE(node.find("aa"));
  // Only an object has members.
  CHECK_FALSE(node.find("a").find("0"));
  CHECK_FALSE(node.find("b").find("text"));
  CHECK(node.find("a").size() == 2);
  CHECK(node.find("b").size() == 0);
}

TEST_CASE("a borrowed node of an empty view is a null") {
  const core::json_node node{JsonView{}};
  REQUIRE(node);
  CHECK(node.kind() == schemacpp::JsonKind::null);
  CHECK_FALSE(node.boolean());
  CHECK_FALSE(node.number());
  CHECK_FALSE(node.string());
  CHECK(node.size() == 0);
  CHECK_FALSE(node.find("key"));
  CHECK(node.source() == "null");
  CHECK(node.to_json().text == "null");
}

TEST_CASE("a borrowed node outlives the view it came from while another view lives") {
  const auto document = JsonView::parse(R"({"outer":{"inner":["kept"]}})");
  REQUIRE(document);
  const auto node = [&] {
    // A child view shares the document; the node borrowed from it stays valid
    // for as long as `document` keeps the document alive.
    const auto outer = document->find("outer").value();
    return core::json_node{outer}.find("inner");
  }();
  CHECK((node && node.kind() == schemacpp::JsonKind::array && node.size() == 1 &&
         node.at(0).string() == "kept"));
}

TEST_CASE("json_node wraps JsonRef and exposes contiguous element/member spans") {
  const auto document = JsonView::parse(R"({"a":[10,20],"b":{"k":"v"}})");
  REQUIRE(document);
  const core::json_node root{*document};
  const auto root_members = root.members();
  REQUIRE(root_members.size() == 2);
  CHECK(root_members[0].key == "a");
  CHECK(root_members[1].key == "b");

  const auto members = document->members();
  const auto [first_key, first_ref] = *members.begin();
  CHECK(first_key == "a");
  const core::json_node from_ref{first_ref};
  const auto elems = from_ref.elements();
  REQUIRE(elems.size() == 2);
  CHECK(elems[0].unsigned_integer() == 10U);
  CHECK(elems[1].unsigned_integer() == 20U);
}

TEST_CASE("json_scanner parses scalars and rejects out-of-range or malformed inputs") {
  {
    core::json_scanner s{" \t\r\n null \n"};
    CHECK(s.peek() == 'n');
    CHECK(s.consume_null());
    CHECK(s.finish());
  }
  {
    core::json_scanner s{" true false "};
    bool b = false;
    REQUIRE(s.consume_bool(b));
    CHECK(b);
    REQUIRE(s.consume_bool(b));
    CHECK_FALSE(b);
    CHECK(s.finish());
  }
  {
    std::int64_t v = 0;
    core::json_scanner s1{"-9223372036854775808"};
    REQUIRE(s1.consume_int64(v));
    CHECK(v == std::numeric_limits<std::int64_t>::min());
    CHECK(s1.finish());

    core::json_scanner s2{"9223372036854775807"};
    REQUIRE(s2.consume_int64(v));
    CHECK(v == std::numeric_limits<std::int64_t>::max());
    CHECK(s2.finish());

    for (const std::string_view bad : {"-0", "01", "1.0", "1e2", "9223372036854775808",
                                       "-9223372036854775809", "\"1\""}) {
      core::json_scanner s{bad};
      CHECK_FALSE(s.consume_int64(v));
    }
  }
  {
    std::uint64_t u = 0;
    core::json_scanner s1{"18446744073709551615"};
    REQUIRE(s1.consume_uint64(u));
    CHECK(u == std::numeric_limits<std::uint64_t>::max());
    CHECK(s1.finish());

    for (const std::string_view bad :
         {"-1", "-0", "01", "1.5", "18446744073709551616"}) {
      core::json_scanner s{bad};
      CHECK_FALSE(s.consume_uint64(u));
    }
  }
}

TEST_CASE("json_scanner parses doubles with Clinger fast path and exact fallback") {
  double d = 0.0;
  {
    core::json_scanner s{"-0"};
    REQUIRE(s.consume_double(d));
    CHECK(d == 0.0);
    CHECK(std::signbit(d));
    CHECK(s.finish());
  }
  {
    core::json_scanner s{"-0.0e-999999"};
    REQUIRE(s.consume_double(d));
    CHECK(d == 0.0);
    CHECK(std::signbit(d));
    CHECK(s.finish());
  }
  {
    core::json_scanner s{"3.14159265358979323846"};
    REQUIRE(s.consume_double(d));
    CHECK(d == 3.141592653589793);
    CHECK(s.finish());
  }
  {
    core::json_scanner s{"5e-324"};
    REQUIRE(s.consume_double(d));
    CHECK(d == std::numeric_limits<double>::denorm_min());
    CHECK(s.finish());
  }
  const std::string huge_cancel = "0." + std::string(1'000'000U, '0') + "1e1000310";
  for (const std::string_view bad :
       {std::string_view{"1e309"}, std::string_view{"1e-400"}, std::string_view{"01"},
        std::string_view{".5"}, std::string_view{"1."}, std::string_view{"1e"},
        std::string_view{"+1"}, std::string_view{"-"}, std::string_view{huge_cancel}}) {
    core::json_scanner s{bad};
    CHECK_FALSE((s.consume_double(d) && s.finish()));
  }
}

TEST_CASE("json_scanner scans zero-copy plain strings and unescapes strictly") {
  const std::string plain = R"("abcdefghijklmnopqrstuvwxyz0123456789 caf)"
                            "\xc3\xa9\"";
  core::json_scanner s1{plain};
  std::string scratch{};
  std::string_view sv{};
  REQUIRE(s1.consume_string_view(sv, scratch));
  CHECK(sv == "abcdefghijklmnopqrstuvwxyz0123456789 caf\xc3\xa9");
  CHECK(sv.data() == plain.data() + 1);
  CHECK(scratch.empty());
  CHECK(s1.finish());

  const std::string escaped = R"("hi\n\t\"\\\/\b\f\r\u0041\u00e9\uD83D\uDE00!")";
  std::string decoded{};
  core::json_scanner s2{escaped};
  REQUIRE(s2.consume_string(decoded));
  CHECK(decoded == "hi\n\t\"\\/\b\f\rA\xc3\xa9\xf0\x9f\x98\x80!");
  CHECK(s2.finish());

  for (const std::string_view bad :
       {R"("\a")", R"("\u123")", R"("\u123G")", R"("\uD800")", R"("\uDC00")",
        R"("\uDC00\uD800")", "\"\t\"", "\"\xff\"", "\"\xc0\x80\"", "\"\xed\xa0\x80\"",
        "\"unterminated"}) {
    core::json_scanner s{bad};
    CHECK_FALSE(s.consume_string(decoded));
  }
}

TEST_CASE("json_scanner iterates containers, saves state, and enforces max depth") {
  const std::string doc =
      R"( { "arr" : [ 1 , 2 ] , "raw" : { "k" : [ true , null ] } , "skip" : "x\ny" } )";
  core::json_scanner s{doc};
  bool empty = true;
  REQUIRE(s.begin_object(empty));
  CHECK_FALSE(empty);
  std::string scratch{};
  std::string_view key{};

  REQUIRE(s.next_key(key, scratch));
  CHECK(key == "arr");
  const auto saved = s.save();
  bool arr_empty = true;
  REQUIRE(s.begin_array(arr_empty));
  CHECK_FALSE(arr_empty);
  std::int64_t elem = 0;
  bool done = false;
  REQUIRE((s.consume_int64(elem) && elem == 1 && s.after_array_element(done) && !done));
  REQUIRE((s.consume_int64(elem) && elem == 2 && s.after_array_element(done) && done));

  // Verify save/restore rewinds cleanly for variant/lookahead callers.
  s.restore(saved);
  std::string_view raw_arr{};
  REQUIRE(s.consume_raw_value(raw_arr));
  CHECK(raw_arr == "[ 1 , 2 ]");
  REQUIRE((s.after_object_value(done) && !done));

  REQUIRE((s.next_key(key, scratch) && key == "raw"));
  std::string_view raw_obj{};
  REQUIRE(s.consume_raw_value(raw_obj));
  CHECK(raw_obj == R"({ "k" : [ true , null ] })");
  REQUIRE((s.after_object_value(done) && !done));

  REQUIRE((s.next_key(key, scratch) && key == "skip"));
  REQUIRE(s.skip_value());
  REQUIRE((s.after_object_value(done) && done));
  CHECK(s.finish());

  const std::string ok_depth = std::string(schemacpp::max_json_depth, '[') +
                               std::string(schemacpp::max_json_depth, ']');
  const std::string too_deep = std::string(schemacpp::max_json_depth + 1U, '[') +
                               std::string(schemacpp::max_json_depth + 1U, ']');
  core::json_scanner s_ok{ok_depth};
  CHECK((s_ok.skip_value() && s_ok.finish()));
  core::json_scanner s_bad{too_deep};
  CHECK_FALSE(s_bad.skip_value());
}
