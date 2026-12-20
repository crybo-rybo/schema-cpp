// schemacpp::name on an enumerator: the string it gives the enumerator in the
// schema, in encoding, in decoding, and in the reason an unknown string is
// rejected with, and every annotation on an enumerator or on an enum that the
// compiler rejects, with its diagnostic.

#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using schemacpp::IssueKind;
using schemacpp::name;

// A value with punctuation, beside an enumerator that keeps its identifier.
enum class Mode : std::uint8_t {
  tools_call[[= name{"tools/call"}]],
  other,
};

struct HasMode {
  Mode mode;

  bool operator==(const HasMode&) const = default;
};

// Values that are C++ keywords.
enum class Access : std::uint8_t {
  public_[[= name{"public"}]],
  private_[[= name{"private"}]],
  internal,
};

// A one-enumerator enum is a constant: the schema states the only value, and
// decoding accepts nothing else.
enum class Version : std::uint8_t {
  v2[[= name{"2.0"}]],
};

struct Envelope {
  Version version;
  std::int32_t id{};

  bool operator==(const Envelope&) const = default;
};

struct Request {
  std::optional<Mode> preferred;
  std::vector<Mode> allowed;

  bool operator==(const Request&) const = default;
};

// A name is any text, so it is escaped where JSON needs it.
enum class Quoted : std::uint8_t {
  said[[= name{"say \"hi\""}]],
  tabbed[[= name{"a\tb"}]],
};

// An annotation that is not schemacpp's is the program's own, and is left alone.
struct Note {};

constexpr Note note{};

enum class Annotated : std::uint8_t {
  first[[= note]][[= name{"1st"}]],
  second[[= 2]],
};

static_assert(
    schemacpp::schema_v<HasMode> ==
    R"({"additionalProperties":false,"properties":{"mode":{"enum":["tools/call","other"],"type":"string"}},"required":["mode"],"type":"object"})");
static_assert(schemacpp::schema_v<Mode> ==
              R"({"enum":["tools/call","other"],"type":"string"})");
static_assert(schemacpp::schema_v<Access> ==
              R"({"enum":["public","private","internal"],"type":"string"})");
static_assert(
    schemacpp::schema_v<Envelope> ==
    R"({"additionalProperties":false,"properties":{"id":{"default":0,"type":"integer"},"version":{"enum":["2.0"],"type":"string"}},"required":["version"],"type":"object"})");
static_assert(
    schemacpp::schema_v<Request> ==
    R"({"additionalProperties":false,"properties":{"allowed":{"items":{"enum":["tools/call","other"],"type":"string"},"type":"array"},"preferred":{"anyOf":[{"enum":["tools/call","other"],"type":"string"},{"type":"null"}]}},"required":["allowed","preferred"],"type":"object"})");
static_assert(schemacpp::schema_v<Quoted> ==
              R"({"enum":["say \"hi\"","a\tb"],"type":"string"})");
static_assert(schemacpp::schema_v<Annotated> ==
              R"({"enum":["1st","second"],"type":"string"})");

TEST_CASE("a named enumerator is written as its name") {
  CHECK(schemacpp::encode(HasMode{.mode = Mode::tools_call})->text ==
        R"({"mode":"tools/call"})");
  CHECK(schemacpp::encode(HasMode{.mode = Mode::other})->text == R"({"mode":"other"})");
  CHECK(schemacpp::encode(Mode::tools_call)->text == R"("tools/call")");
  CHECK(schemacpp::encode(Access::public_)->text == R"("public")");
  CHECK(schemacpp::encode(Access::private_)->text == R"("private")");
  CHECK(schemacpp::encode(Access::internal)->text == R"("internal")");
  CHECK(schemacpp::encode(Quoted::said)->text == R"("say \"hi\"")");
  CHECK(schemacpp::encode(Quoted::tabbed)->text == R"("a\tb")");
  CHECK(schemacpp::encode(Annotated::first)->text == R"("1st")");
  CHECK(schemacpp::encode(Annotated::second)->text == R"("second")");
}

TEST_CASE("a named enumerator is read by its name and not by its identifier") {
  CHECK(schemacpp::decode<HasMode>(R"({"mode":"tools/call"})").value() ==
        HasMode{.mode = Mode::tools_call});
  CHECK(schemacpp::decode<HasMode>(R"({"mode":"other"})").value() ==
        HasMode{.mode = Mode::other});
  CHECK(schemacpp::decode<Access>(R"("public")").value() == Access::public_);
  CHECK(schemacpp::decode<Access>(R"("private")").value() == Access::private_);
  CHECK(schemacpp::decode<Quoted>(R"("say \"hi\"")").value() == Quoted::said);
  CHECK(schemacpp::decode<Quoted>(R"("a\tb")").value() == Quoted::tabbed);

  const auto identifier = schemacpp::decode<HasMode>(R"({"mode":"tools_call"})");
  REQUIRE_FALSE(identifier);
  REQUIRE(identifier.error().issues.size() == 1);
  CHECK(identifier.error().issues[0].kind == IssueKind::unknown_enumerator);
  CHECK(identifier.error().model_message ==
        "$.mode is not a declared enumerator; must be one of: tools/call, other");

  const auto keyword = schemacpp::decode<Access>(R"("public_")");
  REQUIRE_FALSE(keyword);
  CHECK(keyword.error().model_message ==
        "$ is not a declared enumerator; must be one of: public, private, internal");
}

TEST_CASE("a one-enumerator enum is a constant member") {
  CHECK(schemacpp::encode(Envelope{.version = Version::v2, .id = 7})->text ==
        R"({"id":7,"version":"2.0"})");
  CHECK(schemacpp::decode<Envelope>(R"({"id":7,"version":"2.0"})").value() ==
        Envelope{.version = Version::v2, .id = 7});

  const auto other = schemacpp::decode<Envelope>(R"({"id":7,"version":"1.0"})");
  REQUIRE_FALSE(other);
  CHECK(other.error().model_message ==
        "$.version is not a declared enumerator; must be one of: 2.0");
  // The constant is a string, as the schema says, so the number is not it.
  const auto number = schemacpp::decode<Envelope>(R"({"id":7,"version":2.0})");
  REQUIRE_FALSE(number);
  CHECK(number.error().model_message == "$.version must be an enumerator name");
  const auto absent = schemacpp::decode<Envelope>(R"({"id":7})");
  REQUIRE_FALSE(absent);
  CHECK(absent.error().model_message == "$.version is a required member");
}

TEST_CASE("named enumerators round-trip inside an optional and a vector") {
  const Request request{.preferred = Mode::tools_call,
                        .allowed = {Mode::other, Mode::tools_call}};
  const auto encoded = schemacpp::encode(request);
  REQUIRE(encoded);
  CHECK(encoded->text ==
        R"({"allowed":["other","tools/call"],"preferred":"tools/call"})");
  CHECK(schemacpp::decode<Request>(*encoded).value() == request);

  const Request empty{.preferred = std::nullopt, .allowed = {}};
  CHECK(schemacpp::encode(empty)->text == R"({"allowed":[],"preferred":null})");
  CHECK(schemacpp::decode<Request>(*schemacpp::encode(empty)).value() == empty);

  const auto rejected = schemacpp::decode<Request>(
      R"({"allowed":["other","tools_call"],"preferred":"tools_call"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message ==
        "$.preferred is not a declared enumerator; must be one of: tools/call, other\n"
        "$.allowed[1] is not a declared enumerator; must be one of: tools/call, other");
}

TEST_CASE("named enumerators convert without JSON quotes or escaping") {
  static_assert(schemacpp::enumerator_name(Quoted::said) == R"(say "hi")");
  static_assert(schemacpp::enumerator_name(Quoted::tabbed) == "a\tb");
  static_assert(schemacpp::enumerator_named<Quoted>(R"(say "hi")") == Quoted::said);
  static_assert(schemacpp::enumerator_named<Quoted>("a\tb") == Quoted::tabbed);
  static_assert(schemacpp::enumerator_name(Version::v2) == "2.0");
  static_assert(schemacpp::enumerator_named<Version>("2.0") == Version::v2);
  static_assert(!schemacpp::enumerator_named<Version>("v2").has_value());

  for (const Quoted value : {Quoted::said, Quoted::tabbed}) {
    const std::string_view raw = schemacpp::enumerator_name(value);
    CHECK(schemacpp::enumerator_named<Quoted>(std::string{raw}) == value);
    const auto encoded = schemacpp::encode(value);
    REQUIRE(encoded);
    CHECK(schemacpp::escape_json_string(raw) == encoded->text);
    CHECK(schemacpp::decode<Quoted>(*encoded).value() == value);
  }
}

// ---- Rejected at compile time ------------------------------------------------

// A name that lands on another enumerator's name, written or kept.
enum class Twice : std::uint8_t {
  first[[= name{"same"}]],
  second[[= name{"same"}]],
};

enum class Shadowed : std::uint8_t {
  on[[= name{"off"}]],
  off,
};

enum class TwoNames : std::uint8_t {
  value[[= schemacpp::name{"a"}]][[= schemacpp::name{"b"}]],
};

schemacpp::Status accept(const std::int32_t& /*value*/) { return {}; }

enum class Described : std::uint8_t {
  plain,
  value[[= schemacpp::description{"The usual one"}]],
};

enum class Bounded : std::uint8_t {
  value[[= name{"v"}]][[= schemacpp::range{.min = 0}]],
};

enum class Tagged : std::uint8_t {
  value[[= schemacpp::tag{"v"}]],
};

enum class Skipped : std::uint8_t {
  value[[= schemacpp::skip_null]],
};

enum class Checked : std::uint8_t {
  value[[= schemacpp::check<&accept>]],
};

struct HoldsDescribed {
  std::vector<Described> values;
};

// An enum takes the annotations that name its enumerators or describe its
// schema. Those that only an object reads mean nothing on an enum.
enum class[[
  = schemacpp::rename_all{schemacpp::kebab_case}, = schemacpp::description{"Units"},
  = schemacpp::title{"Unit"}, = schemacpp::format{"unit"}, = schemacpp::deprecated,
  = schemacpp::keyword{"examples", R"(["degree-celsius"])"},
  = schemacpp::keyword_string{"$comment", "SI"}, = note
]] Unit : std::uint8_t {
  degree_celsius,
  kelvin,
};

enum class[[= schemacpp::transparent]] Wrapped : std::uint8_t {
  value,
};

enum class[[= schemacpp::tag{"t"}]] TaggedEnum : std::uint8_t {
  value,
};

enum class[[= schemacpp::skip_null]] SkippedEnum : std::uint8_t {
  value,
};

enum class[[= schemacpp::ignore_unknown]] Lenient : std::uint8_t {
  value,
};

enum class[[= schemacpp::check<&accept>]] CheckedEnum : std::uint8_t {
  value,
};

enum class[[= schemacpp::range{.min = 0}]] BoundedEnum : std::uint8_t {
  value,
};

struct HoldsWrapped {
  std::optional<Wrapped> wrapped;
};

// One check serves the three value families, so each rejects such an enum.
static_assert(!schemacpp::SupportedValue<Twice>);
static_assert(!schemacpp::Encodable<Twice>);
static_assert(!schemacpp::Decodable<Twice>);
static_assert(mentions(schemacpp::supported_value_diagnostic<Twice>(),
                       "Twice has enumerators first and second that both map to the "
                       "JSON string \"same\""));
static_assert(mentions(schemacpp::decodable_diagnostic<Shadowed>(),
                       "Shadowed has enumerators on and off that both map to the JSON "
                       "string \"off\""));
static_assert(mentions(schemacpp::encodable_diagnostic<TwoNames>(),
                       "TwoNames::value has more than one schemacpp::name annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Described>(),
                       "Described::value carries schemacpp::description, which does "
                       "not apply to enumerators; an enumerator takes only "
                       "schemacpp::name and schemacpp::title"));
// Beside a name, too: the name does not excuse the annotation next to it.
static_assert(mentions(schemacpp::decodable_diagnostic<Bounded>(),
                       "Bounded::value carries schemacpp::range, which does not "
                       "apply to enumerators"));
static_assert(mentions(schemacpp::encodable_diagnostic<Tagged>(),
                       "Tagged::value carries schemacpp::tag, which does not apply "
                       "to enumerators"));
// An annotation is called by the name of its type.
static_assert(mentions(schemacpp::encodable_diagnostic<Skipped>(),
                       "Skipped::value carries schemacpp::skip_null_t, which does "
                       "not apply to enumerators"));
static_assert(mentions(schemacpp::decodable_diagnostic<Checked>(),
                       "Checked::value carries schemacpp::check_t, which does not "
                       "apply to enumerators"));
// Where the enum is a member's type, the path to the member comes first.
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsDescribed>(),
                       "HoldsDescribed::values[]: {anonymous}::Described::value "
                       "carries schemacpp::description"));
// An annotation that is not schemacpp's is no problem.
static_assert(schemacpp::supported_value_diagnostic<Annotated>().empty());

// Every annotation an enum gives a meaning to is accepted, beside one of the
// program's own.
static_assert(schemacpp::supported_value_diagnostic<Unit>().empty());
static_assert(!schemacpp::SupportedValue<Wrapped>);
static_assert(!schemacpp::Encodable<Wrapped>);
static_assert(!schemacpp::Decodable<Wrapped>);
static_assert(mentions(schemacpp::supported_value_diagnostic<Wrapped>(),
                       "Wrapped carries schemacpp::transparent_t, which does not "
                       "apply to enums; an enum takes only schemacpp::rename_all, "
                       "description, title, format, deprecated, keyword, and "
                       "keyword_string"));
static_assert(mentions(schemacpp::encodable_diagnostic<TaggedEnum>(),
                       "TaggedEnum carries schemacpp::tag, which does not apply "
                       "to enums"));
static_assert(mentions(schemacpp::decodable_diagnostic<SkippedEnum>(),
                       "SkippedEnum carries schemacpp::skip_null_t, which does not "
                       "apply to enums"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Lenient>(),
                       "Lenient carries schemacpp::ignore_unknown_t, which does not "
                       "apply to enums"));
static_assert(mentions(schemacpp::supported_value_diagnostic<CheckedEnum>(),
                       "CheckedEnum carries schemacpp::check_t, which does not "
                       "apply to enums"));
static_assert(mentions(schemacpp::supported_value_diagnostic<BoundedEnum>(),
                       "BoundedEnum carries schemacpp::range, which does not "
                       "apply to enums"));
// Where the enum is a member's type, the path to the member comes first.
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsWrapped>(),
                       "HoldsWrapped::wrapped: {anonymous}::Wrapped carries "
                       "schemacpp::transparent_t"));

// schemacpp-owned annotations need an explicit target, including bare naming rules.
struct[[= schemacpp::camel_case]] MisplacedRule {};
struct MisplacedRuleMember {
  [[= schemacpp::camel_case]] int value;
};
[[ = schemacpp::tool{"Test"}, = schemacpp::camel_case ]] inline void misplaced_rule() {}
static_assert(mentions(schemacpp::supported_value_diagnostic<MisplacedRule>(),
                       "schemacpp::naming_rule"));
static_assert(mentions(schemacpp::decodable_diagnostic<MisplacedRuleMember>(),
                       "schemacpp::naming_rule"));
static_assert(mentions(schemacpp::tools_diagnostic<^^misplaced_rule>(),
                       "schemacpp::naming_rule"));

enum class[[= schemacpp::rename_all{schemacpp::kebab_case}]] Palette12 {
  pale_blue,
  light_red,
  green,
  red[[= schemacpp::name{"red!"}]],
  blue,
  pale_green,
  deep_blue,
  deep_green,
  yellow,
  black,
  white,
  grey
};
static_assert(schemacpp::detail::find_enumerator<Palette12>("red!") == Palette12::red);
static_assert(!schemacpp::detail::find_enumerator<Palette12>("red"));

TEST_CASE("large enum lookup respects custom names and declaration order") {
  constexpr std::array names{"pale-blue", "light-red",  "green",     "red!",
                             "blue",      "pale-green", "deep-blue", "deep-green",
                             "yellow",    "black",      "white",     "grey"};
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto decoded =
        schemacpp::decode<Palette12>("\"" + std::string{names[i]} + "\"");
    REQUIRE(decoded);
    CHECK(*decoded == static_cast<Palette12>(i));
  }
  const auto rejected = schemacpp::decode<Palette12>(R"("grey!")");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message ==
        "$ is not a declared enumerator; must be one of: pale-blue, light-red, green, "
        "red!, blue, pale-green, deep-blue, deep-green, yellow, black, white, grey");
}

} // namespace
