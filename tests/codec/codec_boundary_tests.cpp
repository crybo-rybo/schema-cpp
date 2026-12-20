// The codec at the edges of each scalar: the exact integer bounds and signs, the
// floating-point range, fixed-array sizes, the values encoding rejects, and the
// canonical number spelling encode() writes.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <limits>
#include <optional>
#include <schemacpp/codec.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum class Unit {
  celsius,
  fahrenheit,
};

struct Reading {
  std::array<std::int32_t, 2> fixed{};
  float floating{};
  double ratio{};
  Unit unit{Unit::celsius};
  std::vector<std::uint32_t> values{};
};

// The failure text for `text` decoded as `Type`, or "accepted". A strict decode
// failure gives the host and the model the same text, so this checks that too.
template <typename Type>
[[nodiscard]] std::string rejection(const std::string_view text) {
  const auto decoded =
      schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}});
  if (decoded) {
    return "accepted";
  }
  CHECK(decoded.error().model_message == decoded.error().message);
  return decoded.error().message;
}

template <typename Type>
[[nodiscard]] std::optional<Type> decoded(const std::string_view text) {
  auto value = schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}});
  if (!value) {
    return std::nullopt;
  }
  return *value;
}

// The failure text for encoding `value`, or "accepted". Encoding describes the
// program's own value, so a failure carries nothing for a model.
template <typename Type> [[nodiscard]] std::string encode_rejection(const Type& value) {
  const auto encoded = schemacpp::encode(value);
  const auto verbatim = schemacpp::encode_verbatim(value);
  REQUIRE(encoded.has_value() == verbatim.has_value());
  if (encoded) {
    return "accepted";
  }
  CHECK(encoded.error().model_message.empty());
  CHECK(verbatim.error().message == encoded.error().message);
  return encoded.error().message;
}

} // namespace

TEST_CASE("signed integers decode exactly to their bounds") {
  CHECK(decoded<std::int16_t>("-32768") == std::int16_t{-32768});
  CHECK(decoded<std::int16_t>("32767") == std::int16_t{32767});
  CHECK(rejection<std::int16_t>("-32769") == "$ must be at least -32768");
  CHECK(rejection<std::int16_t>("32768") == "$ must be at most 32767");
  const auto int16_over = schemacpp::decode<std::int16_t>("32768");
  REQUIRE_FALSE(int16_over);
  REQUIRE(int16_over.error().issues.size() == 1);
  CHECK(int16_over.error().issues[0].kind == schemacpp::IssueKind::out_of_range);

  CHECK(decoded<std::int32_t>("-2147483648") ==
        std::numeric_limits<std::int32_t>::min());
  CHECK(decoded<std::int32_t>("2147483647") ==
        std::numeric_limits<std::int32_t>::max());
  CHECK(rejection<std::int32_t>("-2147483649") == "$ must be at least -2147483648");
  CHECK(rejection<std::int32_t>("2147483648") == "$ must be at most 2147483647");

  CHECK(decoded<std::int64_t>("-9223372036854775808") ==
        std::numeric_limits<std::int64_t>::min());
  CHECK(decoded<std::int64_t>("9223372036854775807") ==
        std::numeric_limits<std::int64_t>::max());
  CHECK(rejection<std::int64_t>("9223372036854775808") ==
        "$ must be at most 9223372036854775807");
}

TEST_CASE("an integer is written without a fraction, an exponent, or a negative zero") {
  // An exponent makes a number a double even when its value is whole, and -0 is
  // the double -0.0, so none of these is an integer.
  for (const std::string_view text :
       {"1.0", "1e2", "1E+2", "-0", "-9223372036854775809"}) {
    INFO(text);
    CHECK(rejection<std::int16_t>(text) == "$ must be an integer");
    CHECK(rejection<std::uint16_t>(text) == "$ must be an integer");
  }
  CHECK(rejection<std::int32_t>(R"("1")") == "$ must be an integer");
  CHECK(rejection<std::uint16_t>("false") == "$ must be an integer");
}

TEST_CASE("unsigned integers decode exactly to their bounds and reject a sign") {
  CHECK(decoded<std::uint16_t>("0") == std::uint16_t{0});
  CHECK(decoded<std::uint16_t>("65535") == std::uint16_t{65535});
  CHECK(rejection<std::uint16_t>("65536") == "$ must be at most 65535");
  CHECK(rejection<std::uint16_t>("-1") == "$ must be at least 0");
  const auto uint16_over = schemacpp::decode<std::uint16_t>("65536");
  REQUIRE_FALSE(uint16_over);
  REQUIRE(uint16_over.error().issues.size() == 1);
  CHECK(uint16_over.error().issues[0].kind == schemacpp::IssueKind::out_of_range);

  // The schema leaves the type's limits out, so the issue names them.
  CHECK(rejection<std::uint64_t>("-1") == "$ must be at least 0");

  CHECK(decoded<std::uint64_t>("18446744073709551615") ==
        std::numeric_limits<std::uint64_t>::max());
  // One more no longer fits any integer, so the parser reads it as a double.
  CHECK(rejection<std::uint64_t>("18446744073709551616") == "$ must be an integer");
}

TEST_CASE("an integer out of range names its element and member") {
  constexpr std::string_view prefix =
      R"({"fixed":[1,2],"floating":0,"ratio":0,"unit":"celsius",)";
  CHECK(rejection<Reading>(std::string{prefix} +
                           R"("values":[4294967295,4294967296]})") ==
        "$.values[1] must be at most 4294967295");
  CHECK(rejection<Reading>(std::string{prefix} + R"("values":[1.5]})") ==
        "$.values[0] must be an integer");
  const auto widest =
      decoded<Reading>(std::string{prefix} + R"("values":[4294967295]})");
  REQUIRE(widest);
  CHECK(widest->values == std::vector<std::uint32_t>{4294967295U});
}

TEST_CASE("floating-point values decode from every numeric kind within range") {
  CHECK(decoded<float>("7") == 7.0F);
  CHECK(decoded<float>("-1") == -1.0F);
  CHECK(decoded<float>("1.25") == 1.25F);
  CHECK(decoded<double>("-2") == -2.0);
  CHECK(decoded<double>("18446744073709551615") == 18446744073709551615.0);
  CHECK(decoded<double>("1.7976931348623157e308") ==
        std::numeric_limits<double>::max());

  // Past a float's range, and so small that a float holds only zero.
  for (const std::string_view text : {"1e39", "-1e39", "1e-50", "-1e-50"}) {
    INFO(text);
    CHECK(rejection<float>(text) == "$ must be a finite in-range number");
  }
  CHECK(decoded<float>("0") == 0.0F);
  CHECK(rejection<float>(R"("1.0")") == "$ must be a number");
  CHECK(rejection<double>("null") == "$ must be a number");

  CHECK(rejection<Reading>(R"({"fixed":[1,2],"floating":1e39})") ==
        "$.floating must be a finite in-range number");
}

TEST_CASE("an integer decodes to the nearest floating-point value") {
  // Halfway between two floats, an integer goes to the one with an even
  // significand, and past halfway to the nearer one.
  CHECK(decoded<float>("16777217") == 16777216.0F);
  CHECK(decoded<float>("16777219") == 16777220.0F);
  CHECK(decoded<float>("-16777217") == -16777216.0F);
  CHECK(decoded<double>("9007199254740993") == 9007199254740992.0);
  CHECK(decoded<double>("9007199254740995") == 9007199254740996.0);
  CHECK(decoded<double>("-9007199254740993") == -9007199254740992.0);

  // 2^60 + 2^36 + 1 is just past halfway between two floats, so it rounds up.
  // Rounded to a double first it would sit exactly halfway, and round down.
  CHECK(decoded<float>("1152921573326323713") == 0x1.000002p60F);
  CHECK(decoded<float>("-1152921573326323713") == -0x1.000002p60F);

  // The widest integers of each sign are within a float's range.
  CHECK(decoded<float>("18446744073709551615") == 0x1p64F);
  CHECK(decoded<float>("-9223372036854775808") == -0x1p63F);
  CHECK(decoded<double>("-9223372036854775808") == -0x1p63);
}

TEST_CASE("a float's range ends at its largest and smallest values") {
  // The largest float, spelled exactly and as the double it widens to.
  CHECK(decoded<float>("340282346638528859811704183484516925440") ==
        std::numeric_limits<float>::max());
  CHECK(decoded<float>("3.4028234663852886e38") == std::numeric_limits<float>::max());
  CHECK(decoded<float>("-3.4028234663852886e38") ==
        std::numeric_limits<float>::lowest());
  CHECK(rejection<float>("3.5e38") == "$ must be a finite in-range number");
  CHECK(rejection<float>("-3.5e38") == "$ must be a finite in-range number");

  // Its shortest text, which encoding writes, reads as a double a little above
  // it that still rounds to it. So does every double below the midpoint of the
  // largest float and 2^128, the value one step beyond; the midpoint and
  // anything past it round to no float.
  for (const float largest :
       {std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()}) {
    CAPTURE(largest);
    const auto canonical = schemacpp::encode(largest);
    const auto verbatim = schemacpp::encode_verbatim(largest);
    REQUIRE(canonical);
    REQUIRE(verbatim);
    CHECK(decoded<float>(canonical->text) == largest);
    CHECK(decoded<float>(verbatim->text) == largest);
  }
  CHECK(schemacpp::encode(std::numeric_limits<float>::max())->text == "3.4028235E38");
  CHECK(decoded<float>("3.4028235e38") == std::numeric_limits<float>::max());
  CHECK(decoded<float>("-3.4028235e38") == std::numeric_limits<float>::lowest());
  CHECK(decoded<float>("3.4028235677973362e38") == std::numeric_limits<float>::max());
  CHECK(rejection<float>("3.4028235677973366e38") ==
        "$ must be a finite in-range number");
  CHECK(rejection<float>("-3.4028235677973366e38") ==
        "$ must be a finite in-range number");
  CHECK(rejection<float>("3.4028236e38") == "$ must be a finite in-range number");
  CHECK(rejection<Reading>(R"({"fixed":[1,2],"floating":3.4028236e38})") ==
        "$.floating must be a finite in-range number");
  const auto widest = decoded<Reading>(R"({"fixed":[1,2],"floating":3.4028235e38})");
  REQUIRE(widest);
  CHECK(widest->floating == std::numeric_limits<float>::max());

  // The smallest subnormal float is about 1.4e-45: a number that rounds to it
  // decodes, and one that rounds to zero does not.
  CHECK(decoded<float>("1e-45") == std::numeric_limits<float>::denorm_min());
  CHECK(decoded<float>("-1e-45") == -std::numeric_limits<float>::denorm_min());
  CHECK(rejection<float>("7e-46") == "$ must be a finite in-range number");
  CHECK(decoded<float>("0.0") == 0.0F);
  CHECK(decoded<float>("0e-400") == 0.0F);

  // A double holds whatever the parser accepts.
  CHECK(decoded<double>("5e-324") == std::numeric_limits<double>::denorm_min());
  CHECK(decoded<double>("-1.7976931348623157e308") ==
        std::numeric_limits<double>::lowest());
}

TEST_CASE("fixed arrays require their exact size before their elements") {
  using Fixed = std::array<std::int32_t, 2>;
  CHECK(decoded<Fixed>("[1,2]") == Fixed{1, 2});
  for (const std::string_view text : {"[]", "[1]", "[1,2,3]", "{}", R"("12")"}) {
    INFO(text);
    CHECK(rejection<Fixed>(text) == "$ must be an array of the declared fixed size");
  }
  CHECK(rejection<Fixed>(R"([1,"2"])") == "$[1] must be an integer");
  CHECK(rejection<Reading>(R"({"fixed":[1]})") ==
        "$.fixed must be an array of the declared fixed size");
}

TEST_CASE("encoding rejects a number that JSON cannot spell") {
  for (const double value : {std::numeric_limits<double>::infinity(),
                             -std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
    CHECK(encode_rejection(value) == "$ must be finite");
    CHECK(encode_rejection(static_cast<float>(value)) == "$ must be finite");
    CHECK(encode_rejection(std::vector<double>{1.0, value}) == "$[1] must be finite");
    CHECK(encode_rejection(Reading{.ratio = value}) == "$.ratio must be finite");
  }
  CHECK(encode_rejection(Reading{.floating = std::numeric_limits<float>::max()}) ==
        "accepted");
}

TEST_CASE("encoding rejects an enumeration value with no enumerator") {
  const auto undeclared = static_cast<Unit>(99);
  CHECK(encode_rejection(undeclared) == "$ is not a declared enumerator value");
  CHECK(encode_rejection(std::optional<Unit>{undeclared}) ==
        "$ is not a declared enumerator value");
  CHECK(encode_rejection(Reading{.unit = undeclared}) ==
        "$.unit is not a declared enumerator value");
  CHECK(schemacpp::encode(Unit::fahrenheit)->text == R"("fahrenheit")");
}

TEST_CASE("encode() spells numbers canonically") {
  CHECK(schemacpp::encode(0.1)->text == "0.1");
  CHECK(schemacpp::encode(1.0)->text == "1");
  CHECK(schemacpp::encode(1e20)->text == "1E20");
  CHECK(schemacpp::encode(1e-7)->text == "1E-7");
  // Canonical text keeps negative zero's sign.
  CHECK(schemacpp::encode(-0.0)->text == "-0");
  // A float is spelled as the float it is, not as the double it widens to.
  CHECK(schemacpp::encode(0.7F)->text == "0.7");
  CHECK(schemacpp::encode(std::int16_t{-32768})->text == "-32768");
  CHECK(schemacpp::encode(std::numeric_limits<std::uint64_t>::max())->text ==
        "18446744073709551615");
  CHECK(schemacpp::encode(std::numeric_limits<std::int64_t>::min())->text ==
        "-9223372036854775808");
}

TEST_CASE("canonical encoders retain their original callback signatures") {
  using Writer = schemacpp::Result<schemacpp::Json> (*)(const double&);
  using Appender = schemacpp::Status (*)(const double&, std::string&);
  constexpr Writer write = &schemacpp::encode<double>;
  constexpr Writer checked = &schemacpp::encode_checked<double>;
  constexpr Appender append = &schemacpp::encode_into<double>;

  CHECK(write(1e-7)->text == "1E-7");
  CHECK(checked(1e-7)->text == "1E-7");
  std::string buffer;
  REQUIRE(append(1e-7, buffer));
  CHECK(buffer == "1E-7");
}

TEST_CASE("encode() keeps the digits of a wide whole double that format_json_number() "
          "respells") {
  // Below 2^53 the two agree; above it, encode() keeps std::to_chars' plain digits
  // when they fit a 64-bit integer, and the text reads back as an integer kind.
  CHECK(schemacpp::encode(9007199254740991.0)->text ==
        schemacpp::format_json_number(9007199254740991.0));

  constexpr double wide = 123456789012345680.0;
  const auto encoded = schemacpp::encode(wide);
  REQUIRE(encoded);
  CHECK(encoded->text == "123456789012345680");
  CHECK(schemacpp::format_json_number(wide) == "1.2345678901234568E17");

  const auto from_encode = schemacpp::JsonView::parse(*encoded);
  REQUIRE(from_encode);
  CHECK(from_encode->kind() == schemacpp::JsonKind::unsigned_integer);
  const auto from_format =
      schemacpp::JsonView::parse(schemacpp::Json{.text = "1.2345678901234568E17"});
  REQUIRE(from_format);
  CHECK(from_format->kind() == schemacpp::JsonKind::number);
  CHECK(from_format->number() == wide);
}
