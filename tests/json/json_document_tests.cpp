// The documented decisions of schemacpp's JSON core (src/json/document.hpp), one
// case each. The golden fixtures cover the same ground by the thousand; these
// name the rules.

#include "json/document.hpp"

#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <cfenv>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <schemacpp/detail/json_scanner.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace json = schemacpp::detail::json;
using schemacpp::JsonKind;

[[nodiscard]] json::Document parse_ok(const std::string_view text) {
  auto parsed = json::parse(text);
  REQUIRE(parsed);
  REQUIRE(json::validate(text));
  return std::move(*parsed);
}

[[nodiscard]] bool rejected(const std::string_view text) {
  const bool parsed = json::parse(text).has_value();
  CHECK(json::validate(text) == parsed);
  CHECK((json::check(text) == json::Validity::valid) == parsed);
  return !parsed;
}

[[nodiscard]] std::string canonical(const std::string_view text) {
  return json::write(parse_ok(text));
}

[[nodiscard]] std::string reference_double_spelling(const double value) {
  std::string out{};
  if (std::signbit(value)) {
    out.push_back('-');
  }
  if (value == 0.0) {
    out.push_back('0');
    return out;
  }
  std::array<char, 32> buf{};
  const auto [ptr, ec] = std::to_chars(buf.data(), buf.data() + buf.size(),
                                       std::fabs(value), std::chars_format::scientific);
  REQUIRE(ec == std::errc{});
  std::string digits{};
  const char* p = buf.data();
  for (; *p != 'e'; ++p) {
    if (*p != '.') {
      digits.push_back(*p);
    }
  }
  const bool neg = p[1] == '-';
  int exp = 0;
  for (p += 2; p != ptr; ++p) {
    exp = (exp * 10) + (*p - '0');
  }
  exp = neg ? -exp : exp;
  if (exp >= -4 && exp <= 15) {
    if (exp < 0) {
      out.append("0.");
      out.append(static_cast<std::size_t>(-exp - 1), '0');
      out.append(digits);
    } else if (const auto whole = static_cast<std::size_t>(exp) + 1U;
               digits.size() <= whole) {
      out.append(digits);
      out.append(whole - digits.size(), '0');
    } else {
      out.append(digits.substr(0, whole));
      out.push_back('.');
      out.append(digits.substr(whole));
    }
    return out;
  }
  out.push_back(digits.front());
  if (digits.size() > 1U) {
    out.push_back('.');
    out.append(digits.substr(1));
  }
  out.push_back('E');
  out.append(std::to_string(exp));
  return out;
}

} // namespace

TEST_CASE("json values report their kind and nothing else") {
  const auto document =
      parse_ok(R"({"a":null,"b":true,"c":-3,"d":3,"e":1.5,"f":"x","g":[1],"h":{}})");
  REQUIRE(document.kind() == JsonKind::object);
  CHECK(document.find("a")->is_null());
  CHECK(document.find("b")->boolean() == true);
  CHECK(document.find("c")->signed_integer() == -3);
  CHECK(document.find("c")->unsigned_integer() == std::nullopt);
  CHECK(document.find("d")->unsigned_integer() == 3U);
  CHECK(document.find("d")->signed_integer() == std::nullopt);
  CHECK(document.find("d")->number() == 3.0);
  CHECK(document.find("e")->kind() == JsonKind::number);
  CHECK(document.find("e")->number() == 1.5);
  CHECK(document.find("f")->string() == "x");
  CHECK(document.find("f")->number() == std::nullopt);
  CHECK(document.find("g")->elements().size() == 1);
  CHECK(document.find("g")->size() == 1);
  CHECK(document.find("h")->members().empty());
  CHECK(document.find("missing") == nullptr);
  CHECK(document.find("g")->find("a") == nullptr);
  CHECK(json::Value{}.is_null());
  CHECK(json::Value{}.size() == 0);
  CHECK(json::Value{}.source() == "null");
}

TEST_CASE("json objects sort keys by byte and keep the last duplicate") {
  const auto document = parse_ok(
      "{\"b\":1,\"a\":2,\"\xc3\xa9\":3,\"B\":4,\"a\":5,\"o\":{\"k\":1,\"k\":2}}");
  const auto members = document.members();
  REQUIRE(members.size() == 5);
  CHECK(members[0].key == "B");
  CHECK(members[1].key == "a");
  CHECK(members[2].key == "b");
  CHECK(members[3].key == "o");
  CHECK(members[4].key == "\xc3\xa9");
  CHECK(document.find("a")->unsigned_integer() == 5U);
  CHECK(document.find("o")->find("k")->unsigned_integer() == 2U);
  CHECK(json::write(document) ==
        "{\"B\":4,\"a\":5,\"b\":1,\"o\":{\"k\":2},\"\xc3\xa9\":3}");
  // An escaped key is the same key as its plain spelling.
  CHECK(canonical("{\"A\":1,\"\\u0041\":2}") == R"({"A":2})");
}

TEST_CASE("json objects of many members sort as small ones do") {
  // Forty keys in descending order, each given twice: every member moves, and
  // the second of each pair replaces the first.
  std::string text{"{"};
  for (int index = 39; index >= 0; --index) {
    const auto key = "\"k" + std::string(index < 10 ? "0" : "") + std::to_string(index);
    text += key + "\":0," + key + "\":" + std::to_string(index);
    text += index == 0 ? "}" : ",";
  }
  const auto document = parse_ok(text);
  const auto members = document.members();
  REQUIRE(members.size() == 40);
  for (std::size_t index = 0; index < members.size(); ++index) {
    INFO(index);
    CHECK(members[index].key ==
          "k" + std::string(index < 10 ? "0" : "") + std::to_string(index));
    CHECK(members[index].value.unsigned_integer() == index);
  }
}

// A document's strings and containers live in the chunks of its arena
// (json::Arena). These hold a document to the same answers however many chunks
// it takes and wherever it is moved.
TEST_CASE("json documents of any size keep every value") {
  // Far more values and text than the first chunk holds, so later chunks do.
  constexpr std::size_t count = 20000;
  std::string text{"["};
  for (std::size_t index = 0; index < count; ++index) {
    text += R"({"id":)" + std::to_string(index) + R"(,"name":"item )" +
            std::to_string(index) + R"(","tags":["a\tb",""]})";
    text += index + 1 == count ? "]" : ",";
  }
  const auto document = parse_ok(text);
  const auto elements = document.elements();
  REQUIRE(elements.size() == count);
  for (const std::size_t index : {std::size_t{0}, count / 2, count - 1}) {
    INFO(index);
    CHECK(elements[index].find("id")->unsigned_integer() == index);
    CHECK(elements[index].find("name")->string() == "item " + std::to_string(index));
    const auto tags = elements[index].find("tags")->elements();
    REQUIRE(tags.size() == 2);
    CHECK(tags[0].string() == "a\tb");
    CHECK(tags[1].string() == "");
  }
  CHECK(json::write(document) == text);
}

TEST_CASE("json strings longer than an arena chunk are kept whole") {
  // Longer than the largest chunk, without an escape and with one.
  const std::string plain(3U << 20U, 'x');
  const std::string escaped = plain + "\n" + plain;
  const auto document =
      parse_ok("[\"" + plain + "\",\"" + plain + "\\n" + plain + "\",\"after\"]");
  const auto elements = document.elements();
  REQUIRE(elements.size() == 3);
  CHECK(elements[0].string() == plain);
  CHECK(elements[1].string() == escaped);
  CHECK(elements[2].string() == "after");
}

TEST_CASE("json empty strings and containers are values of their kind") {
  const auto document = parse_ok(R"({"":"","a":[],"o":{}})");
  REQUIRE(document.find("") != nullptr);
  REQUIRE(document.find("")->string().has_value());
  CHECK(document.find("")->string()->empty());
  CHECK(document.find("")->string()->data() != nullptr);
  CHECK(document.find("a")->kind() == JsonKind::array);
  CHECK(document.find("a")->elements().empty());
  CHECK(document.find("o")->kind() == JsonKind::object);
  CHECK(document.find("o")->members().empty());
  // Neither kind has the other's contents, and a scalar has neither's.
  CHECK(document.find("a")->members().empty());
  CHECK(document.find("")->elements().empty());
  CHECK(json::write(document) == R"({"":"","a":[],"o":{}})");
}

TEST_CASE("json values stay valid when their document moves") {
  auto document = parse_ok(R"({"list":[1,"two",{"three":3.5}],"text":"kept"})");
  const json::Value* const list = document.find("list");
  const json::Value* const text = document.find("text");
  const json::Document moved = std::move(document);
  CHECK(moved.find("list") == list);
  CHECK(json::write(*list) == R"([1,"two",{"three":3.5}])");
  CHECK(text->string() == "kept");
  // Moved over, a document frees what it held and takes the other's.
  auto replaced = parse_ok(R"(["first"])");
  replaced = parse_ok(R"(["second"])");
  CHECK(json::write(replaced) == R"(["second"])");
}

TEST_CASE("json strings with escapes do not run into one another") {
  // The parser puts a string with an escape together in one buffer, which each
  // such string starts over.
  const auto document = parse_ok(R"(["long\nfirst string","b","\tc","","e\u00e9"])");
  const auto elements = document.elements();
  REQUIRE(elements.size() == 5);
  CHECK(elements[0].string() == "long\nfirst string");
  CHECK(elements[1].string() == "b");
  CHECK(elements[2].string() == "\tc");
  CHECK(elements[3].string() == "");
  CHECK(elements[4].string() == "e\xc3\xa9");
}

TEST_CASE("json integers are plain digit strings that fit their kind") {
  CHECK(parse_ok("18446744073709551615").unsigned_integer() ==
        std::numeric_limits<std::uint64_t>::max());
  CHECK(parse_ok("-9223372036854775808").signed_integer() ==
        std::numeric_limits<std::int64_t>::min());
  CHECK(parse_ok("18446744073709551616").kind() == JsonKind::number);
  CHECK(canonical("18446744073709551616") == "1.8446744073709552E19");
  CHECK(parse_ok("-9223372036854775809").kind() == JsonKind::number);
  CHECK(parse_ok("0").unsigned_integer() == 0U);
}

TEST_CASE("json Value::integer reads any whole number that fits int64") {
  CHECK(parse_ok("0").integer() == std::int64_t{0});
  CHECK(parse_ok("5").integer() == std::int64_t{5});
  CHECK(parse_ok("-5").integer() == std::int64_t{-5});
  CHECK(parse_ok("9223372036854775807").integer() ==
        std::numeric_limits<std::int64_t>::max());
  CHECK(parse_ok("-9223372036854775808").integer() ==
        std::numeric_limits<std::int64_t>::min());
  for (const std::string_view text :
       {"9223372036854775808", "18446744073709551615", "1.5", "1.0", "-0", "\"5\"",
        "true", "null", "[]", "{}"}) {
    INFO(text);
    CHECK_FALSE(parse_ok(text).integer());
  }
  CHECK_FALSE(json::Value{}.integer());
}

TEST_CASE("json numbers with a fraction or exponent are doubles even when whole") {
  for (const auto text : {"1.0", "1e2", "1E+2", "0e5", "1.0e19"}) {
    INFO(text);
    CHECK(parse_ok(text).kind() == JsonKind::number);
  }
  // A whole double is spelled without a fraction.
  CHECK(canonical("1.0") == "1");
  CHECK(canonical("1E+2") == "100");
}

TEST_CASE("json negative zero is the double -0.0 and keeps its sign") {
  for (const auto text : {"-0", "-0.0", "-0e5", "-0.0E-3"}) {
    INFO(text);
    const auto zero = parse_ok(text);
    CHECK(zero.kind() == JsonKind::number);
    CHECK(std::signbit(*zero.number()));
    CHECK(json::write(zero) == "-0");
  }
  CHECK(canonical("0.0") == "0");
}

TEST_CASE("json doubles take the canonical spelling") {
  CHECK(canonical("0.1") == "0.1");
  CHECK(canonical("0.30000000000000004") == "0.30000000000000004");
  CHECK(canonical("0.0001") == "0.0001");
  CHECK(canonical("0.00001") == "1E-5");
  CHECK(canonical("1.5e15") == "1500000000000000");
  CHECK(canonical("1.5e16") == "1.5E16");
  CHECK(canonical("-2.5E-3") == "-0.0025");
  CHECK(canonical("123e-10") == "1.23E-8");
  CHECK(canonical("1.7976931348623157e308") == "1.7976931348623157E308");
  CHECK(canonical("5e-324") == "5E-324");
  CHECK(canonical("1.00000000000000011102230246251565404236316680908203125") == "1");
  CHECK(canonical("1.00000000000000011102230246251565404236316680908203126") ==
        "1.0000000000000002");
}

TEST_CASE("json double formatting matches std::to_chars across boundary and random "
          "doubles") {
  const auto check_bits = [](const std::uint64_t bits) {
    const double value = std::bit_cast<double>(bits);
    const std::string actual = schemacpp::format_json_number(value);
    const std::string expected = reference_double_spelling(value);
    if (actual != expected) {
      CAPTURE(bits, value, actual, expected);
      FAIL_CHECK("format_json_number diverged from std::to_chars");
    }
  };

  check_bits(0ULL);
  check_bits(std::uint64_t{1} << 63U);
  for (std::uint64_t sub = 1; sub <= 256; ++sub) {
    check_bits(sub);
    check_bits(sub | (std::uint64_t{1} << 63U));
  }
  for (std::uint64_t exp = 1; exp < 2047; ++exp) {
    const std::uint64_t base = exp << 52U;
    for (const std::int64_t delta : {-2, -1, 0, 1, 2}) {
      const auto bits =
          static_cast<std::uint64_t>(static_cast<std::int64_t>(base) + delta);
      if ((bits >> 52U) < 2047U) {
        check_bits(bits);
      }
    }
  }
  std::uint64_t state = 0x9e3779b97f4a7c15ULL;
  for (int i = 0; i < 20000; ++i) {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    z ^= z >> 31U;
    if (((z >> 52U) & 0x7FFU) == 0x7FFU) {
      z ^= std::uint64_t{1} << 52U;
    }
    check_bits(z);
  }
}

TEST_CASE("json numbers a double cannot hold are rejected") {
  CHECK(rejected("1e400"));
  CHECK(rejected("-1e400"));
  CHECK(rejected("1.7976931348623159e308"));
  CHECK(rejected("1e-400"));
  CHECK(rejected("2.4703282292062327e-324"));
  CHECK(canonical("2.4703282292062328e-324") == "5E-324");
  CHECK(canonical("0e99999999999999999999") == "0");
  CHECK(rejected(std::string(400, '9')));
  // Saturated leading zeros + huge exponent must not cancel in validate().
  CHECK(rejected("0." + std::string(1'000'000, '0') + "1e1000310"));
  CHECK(canonical("0." + std::string(1'000'000, '0') + "1e1000309") == "1E308");
  CHECK(canonical("0." + std::string(1'000'000, '0') + "1e1000001") == "1");
}

TEST_CASE("json number grammar is RFC 8259's") {
  for (const auto text :
       {"01", "-01", "+1", "-", "1.", ".5", "1e", "1e+", "0x10", "NaN", "Infinity",
        "-Infinity", "--1", "1.5.", "1e5e5", "123abc"}) {
    INFO(text);
    CHECK(rejected(text));
  }
}

TEST_CASE("json strings decode escapes and surrogate pairs") {
  CHECK(parse_ok(R"("\"\\\/\b\f\n\r\t")").string() == "\"\\/\b\f\n\r\t");
  CHECK(parse_ok("\"\\u0041\\u00e9\\u20AC\"").string() == "A\xc3\xa9\xe2\x82\xac");
  CHECK(parse_ok("\"\\ud83d\\ude00\"").string() == "\xf0\x9f\x98\x80");
  CHECK(parse_ok("\"\\u0000\"").string() == std::string_view{"\0", 1});
  CHECK(rejected("\"\\ud83d\""));
  CHECK(rejected("\"\\ude00\""));
  CHECK(rejected("\"\\udc00\\ud800\""));
  CHECK(rejected("\"\\ud83d\\u0041\""));
  CHECK(rejected("\"\\ud83dx\""));
  CHECK(rejected("\"\\u00G1\""));
  CHECK(rejected(R"("\a")"));
  CHECK(rejected(R"("\x41")"));
}

TEST_CASE("json strings hold strictly valid UTF-8 and no raw control characters") {
  CHECK(parse_ok("\"\xf4\x8f\xbf\xbf\xed\x9f\xbf\x7f\"").string() ==
        "\xf4\x8f\xbf\xbf\xed\x9f\xbf\x7f");
  for (const auto text :
       {"\"\xc0\x80\"", "\"\xc1\xbf\"", "\"\xe0\x80\x80\"", "\"\xf0\x8f\xbf\xbf\"",
        "\"\xed\xa0\x80\"", "\"\xf4\x90\x80\x80\"", "\"\xf5\x80\x80\x80\"", "\"\xff\"",
        "\"\x80\"", "\"\xc3\"", "\"\xe2\x82\"", "{\"\xff\":1}", "\"\x01\"", "\"\t\""}) {
    INFO(text);
    CHECK(rejected(text));
  }
  CHECK(rejected(std::string_view{"\"a\0b\"", 5}));
}

TEST_CASE("json documents are exactly one value") {
  for (const auto text :
       {"", " ", " \t\r\n", "{} {}", "1 2", "[1] x", "{\"a\":1,}", "[1,]", "[,1]",
        "{a:1}", "\xef\xbb\xbf{}", "\x0c{}", "{} // c", "[1}"}) {
    INFO(text);
    CHECK(rejected(text));
  }
  CHECK(rejected(std::string_view{"{}\0", 3}));
  CHECK(canonical(" \t\r\n{ \"a\" : [ 1 , 2 ] }\n") == R"({"a":[1,2]})");
}

TEST_CASE("json nesting stops at max_depth") {
  const auto nest = [](const std::size_t depth) {
    return std::string(depth, '[') + std::string(depth, ']');
  };
  CHECK(json::max_depth == 256);
  CHECK(json::parse(nest(256)));
  CHECK(rejected(nest(257)));
  CHECK(rejected(std::string(256, '[') + "{}" + std::string(256, ']')));
  CHECK(rejected(std::string(100000, '[')));
}

TEST_CASE("json check says when nesting is what stopped the read") {
  CHECK(json::check(std::string(256, '[') + std::string(256, ']')) ==
        json::Validity::valid);
  CHECK(json::check(std::string(257, '[') + std::string(257, ']')) ==
        json::Validity::too_deep);
  CHECK(json::check(std::string(257, '[')) == json::Validity::too_deep);
  // Nesting inside the limit, then a problem of another kind.
  CHECK(json::check(std::string(256, '[') + "\"\xff\"" + std::string(256, ']')) ==
        json::Validity::invalid);
  CHECK(json::check(std::string(256, '[')) == json::Validity::invalid);
  CHECK(json::check("{") == json::Validity::invalid);
}

TEST_CASE("json quoting escapes only what JSON requires") {
  CHECK(json::quote(std::string_view{"q\" b\\ /\b\f\n\r\t\x01\x1f\x7f\0", 16}) ==
        std::string{"\"q\\\" b\\\\ /\\b\\f\\n\\r\\t\\u0001\\u001F\x7f\\u0000\""});
  CHECK(json::quote("caf\xc3\xa9") == "\"caf\xc3\xa9\"");
  CHECK(json::quote("") == R"("")");
  std::string appended{"x"};
  json::append_quoted(appended, "y");
  CHECK(appended == R"(x"y")");
  CHECK(canonical("\"\\u001f\\u007f\\/\"") == "\"\\u001F\x7f/\"");
}

namespace {

[[nodiscard]] std::vector<double> shortest_double_cases() {
  std::vector<double> values{0.0, -0.0, std::numeric_limits<double>::denorm_min(),
                             std::numeric_limits<double>::min(),
                             std::numeric_limits<double>::max()};
  for (int exp = -1074; exp < 1024; ++exp) {
    const double power = std::ldexp(1.0, exp);
    values.insert(values.end(),
                  {power, std::nextafter(power, 0.0),
                   std::nextafter(power, std::numeric_limits<double>::max())});
  }
  for (int step = 0; step < 32; ++step) {
    values.push_back(std::ldexp(1.0, 54) + (4.0 * static_cast<double>(step)));
    values.push_back(std::ldexp(1.0, 73) + std::ldexp(static_cast<double>(step), 21));
  }
  const auto parsed = [](const std::string& text) {
    double value{};
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
  };
  for (int exp = -323; exp <= 308; ++exp) {
    values.push_back(parsed("1e" + std::to_string(exp)));
  }
  for (const std::string_view coeff :
       {"1", "12", "123", "1234", "12345", "123456", "1234567", "99999"}) {
    for (int exp = -8; exp <= 22; ++exp) {
      values.push_back(parsed(std::string{coeff} + "e" + std::to_string(exp)));
    }
  }
  std::mt19937_64 rng{20261220ULL};
  for (int i = 0; i < 6000; ++i) {
    const auto value = std::bit_cast<double>(rng());
    if (std::isfinite(value)) {
      values.push_back(value);
    }
  }
  for (const double value : std::vector<double>{values}) {
    values.push_back(-value);
  }
  return values;
}

} // namespace

TEST_CASE("append_shortest_json_number matches std::to_chars bit-for-bit") {
  std::string non_finite{};
  schemacpp::detail::append_shortest_json_number(
      non_finite, std::numeric_limits<double>::quiet_NaN());
  CHECK(non_finite == "null");
  non_finite.clear();
  schemacpp::detail::append_shortest_json_number(
      non_finite, std::numeric_limits<double>::infinity());
  CHECK(non_finite == "null");

  std::size_t mismatches = 0;
  std::string got{};
  std::array<char, 32> ref_buf{};
  for (const double value : shortest_double_cases()) {
    got.clear();
    schemacpp::detail::append_shortest_json_number(got, value);
    const auto [end, ec] =
        std::to_chars(ref_buf.data(), ref_buf.data() + ref_buf.size(), value);
    REQUIRE(ec == std::errc{});
    const std::string_view expected{ref_buf.data(), end};
    if (got != expected && ++mismatches <= 5) {
      UNSCOPED_INFO("value=" << value << " expected=" << expected << " got=" << got);
    }
  }
  CHECK(mismatches == 0);
}

TEST_CASE("decimal conversion is independent of the thread rounding mode") {
  struct restore_rounding {
    int saved{std::fegetround()};
    ~restore_rounding() { std::fesetround(saved); }
  } restore;
  for (int mode : {FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO, FE_TONEAREST}) {
    REQUIRE(std::fesetround(mode) == 0);
    for (std::string_view text :
         {"0.1", "-0.1", "0.1000000000000000000000", "1e-1", "-1e-1"}) {
      const double expected = text.front() == '-' ? -0.1 : 0.1;
      CHECK(parse_ok(text).number() == expected);
      schemacpp::detail::json_scanner scanner{text};
      double number{};
      REQUIRE(scanner.consume_double(number));
      CHECK(number == expected);
    }
  }
}

TEST_CASE("string scanning handles borrows adjacent to special bytes") {
  CHECK(schemacpp::escape_json_string("#\"abcdef") == R"("#\"abcdef")");
  CHECK(schemacpp::escape_json_string("]\\abcdef") == R"("]\\abcdef")");
  CHECK(canonical(R"(["#","abcdefgh"])") == R"(["#","abcdefgh"])");
}
