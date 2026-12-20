// The error vocabulary of error.hpp as a C++23 consumer sees it: how a path is
// spelled, that failures which are not decode failures carry no issues, and what
// rejection() and tool_error() build.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <limits>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Path = std::vector<schemacpp::PathSegment>;

} // namespace

TEST_CASE("json_path spells identifier keys as members and indexes as elements") {
  CHECK(schemacpp::json_path(Path{}) == "$");
  CHECK(schemacpp::json_path(Path{"shapes", 0UZ, "radius"}) == "$.shapes[0].radius");
  CHECK(schemacpp::json_path(Path{0UZ, 12UZ}) == "$[0][12]");
  CHECK(schemacpp::json_path(Path{"_private", "Camel9", "x_1"}) ==
        "$._private.Camel9.x_1");
  CHECK(schemacpp::json_path(Path{std::numeric_limits<std::size_t>::max()}) ==
        "$[18446744073709551615]");
}

TEST_CASE("json_path quotes every other key as a JSON string literal") {
  const auto spelled = [](const std::string& key) {
    return schemacpp::json_path(Path{key});
  };
  // Keys that dot shorthand would misread as more steps, as an index, or as the
  // root, and the empty key.
  CHECK(spelled("a.b") == R"($["a.b"])");
  CHECK(spelled("[0]") == R"($["[0]"])");
  CHECK(spelled("0") == R"($["0"])");
  CHECK(spelled("1st") == R"($["1st"])");
  CHECK(spelled("$") == R"($["$"])");
  CHECK(spelled("") == R"($[""])");
  CHECK(spelled("content-type") == R"($["content-type"])");
  CHECK(spelled("a b") == R"($["a b"])");
  // The literal is escaped as the canonical writer escapes strings, so a quote
  // or bracket inside a key cannot end it.
  CHECK(spelled("\"") == R"($["\""])");
  CHECK(spelled("\"]") == R"($["\"]"])");
  CHECK(spelled("\\") == R"($["\\"])");
  CHECK(spelled("line\nbreak") == R"($["line\nbreak"])");
  CHECK(spelled(std::string(1, '\x01')) == R"($["\u0001"])");
  // Non-ASCII letters are quoted too, and pass through unescaped.
  CHECK(spelled("caf\xc3\xa9") == "$[\"caf\xc3\xa9\"]");
  for (const std::string key : {"a.b", "\"]", "\\", "\x1f", "\x7f", "caf\xc3\xa9"}) {
    CHECK(spelled(key) == "$[" + schemacpp::escape_json_string(key) + "]");
  }
  CHECK(schemacpp::json_path(Path{"a.b", 1UZ, "c"}) == R"($["a.b"][1].c)");
}

TEST_CASE("failures other than decoding carry no issues") {
  const auto parsed = schemacpp::JsonView::parse(schemacpp::Json{.text = "{"});
  REQUIRE_FALSE(parsed);
  CHECK(parsed.error().issues.empty());
  CHECK(parsed.error().location == schemacpp::JsonLocation{1, 1, 2});
  CHECK(parsed.error().json_error == schemacpp::JsonErrorKind::unexpected_end_of_input);
  CHECK(schemacpp::tool_error("not today").issues.empty());
  CHECK_FALSE(schemacpp::tool_error("not today").location);
  CHECK_FALSE(schemacpp::tool_error("not today").json_error);
}

TEST_CASE("rejection tells the host the model's text unless it is given its own") {
  const auto alone = schemacpp::rejection("must be a known city");
  CHECK(alone.model_message == "must be a known city");
  CHECK(alone.message == "must be a known city");
  CHECK(alone.issues.empty());

  const auto both =
      schemacpp::rejection("must be a known city", "has no row in cities");
  CHECK(both.model_message == "must be a known city");
  CHECK(both.message == "has no row in cities");
  CHECK(both.issues.empty());
}

TEST_CASE("rejection and tool_error build the same error from the same text") {
  // Error has no operator==, so each member is compared. The empty texts are the
  // edges of the host text's fallback.
  const std::vector<std::pair<std::string, std::string>> texts{
      {"must be a known city", ""},
      {"must be a known city", "has no row in cities"},
      {"", "has no row in cities"},
      {"", ""},
  };
  for (const auto& [model, host] : texts) {
    const auto rejected = schemacpp::rejection(model, host);
    const auto refused = schemacpp::tool_error(model, host);
    CHECK(rejected.message == refused.message);
    CHECK(rejected.model_message == refused.model_message);
    CHECK(rejected.issues == refused.issues);
  }
}

TEST_CASE("json_pointer formats the string form of RFC 6901 from path segments") {
  CHECK(schemacpp::json_pointer(Path{}) == "");
  CHECK(schemacpp::json_pointer(Path{""}) == "/");
  CHECK(schemacpp::json_pointer(Path{"a/b~c", 2UZ}) == "/a~1b~0c/2");
  CHECK(schemacpp::json_pointer(Path{"~1/~0", "", "01", 0UZ}) == "/~01~1~00//01/0");
  CHECK(schemacpp::json_pointer(Path{"a.b", "星", "\"%# "}) == "/a.b/星/\"%# ");
  CHECK(schemacpp::json_pointer(Path{std::numeric_limits<std::size_t>::max()}) ==
        "/" + std::to_string(std::numeric_limits<std::size_t>::max()));
}

TEST_CASE("JsonView::parse classifies every JsonErrorKind in C++23") {
  using enum schemacpp::JsonErrorKind;
  struct Sample {
    std::string_view text;
    schemacpp::JsonErrorKind kind;
  };
  const std::string too_deep(schemacpp::max_json_depth + 1U, '[');
  for (const auto& [text, kind] : std::vector<Sample>{
           {"", empty_input},
           {" \n\t", empty_input},
           {"{", unexpected_end_of_input},
           {"[1,", unexpected_end_of_input},
           {"tru", unexpected_end_of_input},
           {"{} x", trailing_text},
           {"01", trailing_text},
           {"}", invalid_syntax},
           {"{1:2}", invalid_syntax},
           {R"({"a" 1})", invalid_syntax},
           {"[1 2]", invalid_syntax},
           {R"({"a":1 "b":2})", invalid_syntax},
           {"-x", invalid_syntax},
           {"1e400", number_out_of_range},
           {R"("abc)", unterminated_string},
           {"\"a\nb\"", control_character},
           {R"("a\qb")", invalid_escape},
           {R"("\uD800")", invalid_escape},
           {"\"\xFF\"", invalid_utf8},
           {too_deep, nesting_too_deep},
       }) {
    CAPTURE(text);
    const auto parsed = schemacpp::JsonView::parse(text);
    REQUIRE_FALSE(parsed);
    CHECK(parsed.error().json_error == kind);
    CHECK(parsed.error().location.has_value());
  }

  constexpr schemacpp::JsonParseOptions unique{.reject_duplicate_keys = true};
  const auto escaped_dup = schemacpp::JsonView::parse(R"({"a":1,"\u0061":2})", unique);
  REQUIRE_FALSE(escaped_dup);
  CHECK(escaped_dup.error().json_error == duplicate_key);
  CHECK(escaped_dup.error().location == schemacpp::JsonLocation{7, 1, 8});

  // Syntax errors take precedence over duplicate keys.
  const auto trailing = schemacpp::JsonView::parse(R"({"a":1,"\u0061":2}?)", unique);
  REQUIRE_FALSE(trailing);
  CHECK(trailing.error().json_error == trailing_text);
  const auto malformed = schemacpp::JsonView::parse(R"({"a":1,"\u0061":2,})", unique);
  REQUIRE_FALSE(malformed);
  CHECK(malformed.error().json_error == invalid_syntax);
}
