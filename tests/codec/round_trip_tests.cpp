// What encode writes, decode reads back as an equal value: generated values of two
// models that use most of what the codec supports, and the same documents damaged.
// A failure prints its seed and the encoded text, and the seed alone repeats it.
//
// Some values do not come back, as docs/guide.md says, and the models leave them out:
//   - state that is not written: a `skip` member, and what `default_on_error` or
//     `normalize` replaces;
//   - a whole `double` beside an integer in a variant, which reads back as the
//     integer;
//   - whitespace around raw JSON, which decoding drops;
//   - an initializer that breaks its member's own constraint, which decoding
//     trusts when the member is absent and validate rejects.

#include <array>
#include <bit>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <initializer_list>
#include <inplace_vector>
#include <limits>
#include <map>
#include <memory>
#include <meta>
#include <optional>
#include <random>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

template <typename Type>
concept raw_json =
    std::same_as<Type, schemacpp::Json> || std::same_as<Type, schemacpp::JsonObject> ||
    std::same_as<Type, schemacpp::JsonArray>;

// Raw JSON is equal when it is the same value: encode re-spells its text. The defaulted
// operators and the containers of the models below find this one only in the library's
// namespace, and the library has none. If it ever gets one, delete this.
template <typename Type>
concept has_own_equality = requires(const Type& value) { value == value; };
static_assert(!has_own_equality<schemacpp::Json> &&
              !has_own_equality<schemacpp::JsonObject> &&
              !has_own_equality<schemacpp::JsonArray>);
namespace schemacpp {
template <raw_json Raw> static bool operator==(const Raw& left, const Raw& right) {
  return JsonView::parse(left.text).value() == JsonView::parse(right.text).value();
}
} // namespace schemacpp

namespace {

using namespace schemacpp::annotations;
using schemacpp::Json;

// ---- Models ------------------------------------------------------------------

enum class[[= rename_all{schemacpp::screaming_snake_case}]] Level {
  low_water,
  high_water,
  other[[= name{"n/a \"\\\n"}]],
};

struct[[ = tag{"circle"}, = tag_key{"kind"} ]] Circle {
  double radius{};
  bool operator==(const Circle&) const = default;
};

struct[[ = tag{"label"}, = tag_key{"kind"}, = default_tag ]] Label {
  std::string text;
  [[= extra]] std::map<std::string, Json> rest;
  bool operator==(const Label&) const = default;
};

struct[[= skip_null]] Page {
  std::optional<std::string> next_cursor;
  [[= emit_null]] std::optional<std::uint64_t> total;
  bool operator==(const Page&) const = default;
};

struct Tree {
  std::string label;
  std::vector<Tree> children;
  std::map<std::string, Tree> named;
  std::optional<std::indirect<Tree>> next;
  bool operator==(const Tree&) const = default;
};

struct[[= transparent]] Port {
  std::uint16_t value{};
  bool operator==(const Port&) const = default;
};

struct[[= rename_all{schemacpp::camel_case}]] Document {
  bool flag{};
  std::int16_t short_integer{};
  std::int64_t signed_integer;
  std::uint64_t unsigned_integer = 7;
  float single_float{};
  double double_float = 1.5;
  std::string some_text = "a default";
  std::vector<std::byte> raw_bytes;
  schemacpp::literal<"2.0"> version;
  Level level = Level::high_water;
  Port port;
  [[= name{"a \"key\" to \\ escape\n\u00E9"}]] std::string renamed;
  [[= alias{"old_name"}]] std::string aliased;

  std::optional<double> nullable = 2.5;
  [[= skip_null]] std::optional<std::string> omitted = "absent means empty";
  [[= flatten]] Page page;

  std::vector<std::optional<std::string>> texts;
  std::inplace_vector<bool, 3> flags;
  std::array<Level, 2> levels{};
  std::set<double> numbers;
  std::unordered_set<std::string> words;
  std::set<std::pair<std::int32_t, std::string>> pairs;
  std::tuple<std::int32_t, std::string, std::vector<float>> mixed;
  std::map<std::string, std::vector<std::int64_t>> by_name;
  std::unordered_map<std::string, std::uint32_t> unordered;
  std::flat_map<std::string, std::optional<Level>> flat;

  std::vector<std::variant<std::monostate, std::string, Circle, Label>> tagged;
  std::vector<
      std::variant<std::monostate, bool, std::int64_t, Level, std::vector<Port>, Page>>
      by_kind;
  std::variant<double, std::string> number_or_text;

  Json raw{"null"};
  schemacpp::JsonObject raw_object;
  schemacpp::JsonArray raw_array;
  Tree tree;
  [[= extra]] std::map<std::string, Json> extensions;

  bool operator==(const Document&) const = default;
};

// Loose enough that a fair share of the generated values meet every rule.
struct[[= transparent]] Percentage {
  [[= range{.max = 1e300}]] double value{};
  bool operator==(const Percentage&) const = default;
};

[[nodiscard]] schemacpp::Status is_not_quoted(const std::string& text) {
  return text.starts_with('"') ? schemacpp::fail("must not start with a quote")
                               : schemacpp::Status{};
}

struct Checked {
  [[= range{.min = -9007199254740992.0}]] double number{};
  [[= range{.exclusive_min = -0x1p62, .max = 0x1p62}]] std::int64_t integer{};
  [[ = length{.max = 6}, = check<&is_not_quoted> ]] std::string text;
  [[= items{.max = 2}]] std::vector<Percentage> parts;
  [[= properties{.max = 2}]] std::map<std::string, Percentage> named;
  [[= multiple_of{0.5}]] std::optional<double> halves;
  // The generator makes 0.1f often, and a float is written as another number.
  [[= range{.min = 0.1f}]] std::optional<float> gain;
  [[= range{.exclusive_max = 0.1f}]] std::optional<float> loss;

  [[= validator]] schemacpp::Status not_all_empty() const {
    return parts.empty() && named.empty()
               ? schemacpp::fail("must have a part or a named part")
               : schemacpp::Status{};
  }
  bool operator==(const Checked&) const = default;
};

// ---- Generated values --------------------------------------------------------

template <typename Type>
concept tuple_like = requires { std::tuple_size<Type>::value; };
template <typename Type>
concept growing = !std::same_as<Type, std::string> &&
                  requires(Type value, typename Type::value_type element) {
                    value.insert(value.end(), element);
                  };

// Makes a value of any type that a model uses. Reflection fills in a class member by
// member, so a member added to a model is covered without a change here.
class Generator {
public:
  explicit Generator(const std::uint64_t seed) : engine_{seed} {}

  // Not a standard distribution, whose results are the library's own to choose.
  [[nodiscard]] std::size_t below(const std::size_t count) { return engine_() % count; }

  template <typename Value>
  [[nodiscard]] Value pick(const std::initializer_list<Value> values) {
    return values.begin()[below(values.size())];
  }

  template <std::integral Type> [[nodiscard]] Type make() {
    using limits = std::numeric_limits<Type>;
    const auto any = static_cast<Type>(engine_());
    return pick({any, any, Type{0}, Type{1}, limits::min(), limits::max()});
  }

  template <std::floating_point Type> [[nodiscard]] Type make() {
    using limits = std::numeric_limits<Type>;
    using Bits = std::conditional_t<sizeof(Type) == 4, std::uint32_t, std::uint64_t>;
    const auto any = std::bit_cast<Type>(static_cast<Bits>(engine_()));
    return pick({std::isfinite(any) ? any : Type{0}, static_cast<Type>(make<int>()) / 8,
                 -Type{0}, static_cast<Type>(0.1), Type{0x1p53F}, Type{0x1p64F},
                 limits::max(), limits::lowest(), limits::min(), limits::denorm_min()});
  }

  template <typename Type>
    requires std::is_enum_v<Type>
  [[nodiscard]] Type make() {
    if constexpr (std::same_as<Type, std::byte>) {
      return static_cast<Type>(engine_());
    } else {
      constexpr auto names = schemacpp::enumerators_v<Type>;
      return schemacpp::enumerator_named<Type>(names[below(names.size())]).value();
    }
  }

  template <std::same_as<std::string> Type> [[nodiscard]] Type make() {
    using namespace std::string_view_literals;
    Type text{};
    for (auto count = below(4); count > 0; --count) {
      text += pick({"a"sv, "Zz 9"sv, "\""sv, "\\"sv, "/"sv, "\n"sv, "\0"sv, "\x1F"sv,
                    "\x7F"sv, "}"sv, "~1"sv, "\u00E9"sv, "\u2028"sv, "\U0001F600"sv});
    }
    return text;
  }

  template <raw_json Type> [[nodiscard]] Type make() {
    using namespace std::string_view_literals;
    const auto object =
        pick({"{}"sv, R"({ "z":1.50, "a":{"\u0061":[]} })"sv, R"({"a":1,"a":2})"sv});
    const auto array = pick({"[]"sv, "[ 1 ,\t[ ], -0, true]"sv});
    const auto scalar = pick(
        {"null"sv, "123456789012345678901234"sv, "1e-7"sv, R"("\ud83d\ude00\/")"sv});
    if constexpr (std::same_as<Type, schemacpp::JsonObject>) {
      return {std::string{object}};
    } else if constexpr (std::same_as<Type, schemacpp::JsonArray>) {
      return {std::string{array}};
    } else {
      return {std::string{pick({object, array, scalar})}};
    }
  }

  template <typename Type>
    requires requires(Type value) { value.has_value(); }
  [[nodiscard]] Type make() {
    if (below(3) == 0 || depth_ == max_depth) {
      return std::nullopt;
    }
    return make<typename Type::value_type>();
  }

  template <typename Type>
    requires requires(Type value) { value.valueless_after_move(); }
  [[nodiscard]] Type make() {
    return Type{make<typename Type::value_type>()};
  }

  template <growing Type> [[nodiscard]] Type make() {
    Type values{};
    for (auto count = depth_ == max_depth ? 0 : below(4); count > 0; --count) {
      values.insert(values.end(), make<typename Type::value_type>());
    }
    return values;
  }

  template <tuple_like Type> [[nodiscard]] Type make() {
    return [&]<std::size_t... Index>(std::index_sequence<Index...>) {
      return Type{make<std::remove_const_t<std::tuple_element_t<Index, Type>>>()...};
    }(std::make_index_sequence<std::tuple_size_v<Type>>{});
  }

  template <typename Type>
    requires requires(Type value) { value.valueless_by_exception(); }
  [[nodiscard]] Type make() {
    auto chosen = below(std::variant_size_v<Type>);
    template for (constexpr auto alternative :
                  std::define_static_array(std::meta::template_arguments_of(^^Type))) {
      if (chosen-- == 0) {
        return make<typename[:alternative:]>();
      }
    }
    std::unreachable();
  }

  // An aggregate, or one with nothing to fill in, such as a literal.
  template <typename Type> [[nodiscard]] Type make() {
    Type value{};
    ++depth_;
    template for (constexpr auto member :
                  std::define_static_array(std::meta::nonstatic_data_members_of(
                      ^^Type, std::meta::access_context::current()))) {
      value.[:member:] = make<typename[:std::meta::type_of(member):]>();
    }
    --depth_;
    return value;
  }

private:
  // Objects this deep hold empty containers, which ends a recursive model.
  static constexpr int max_depth = 4;

  std::mt19937_64 engine_;
  int depth_{};
};

// ---- Properties --------------------------------------------------------------

// Every spelling of `value` reads back as an equal value, which is written as `value`
// was. Text tells -0 from 0, and the shortest numbers one double from the next.
template <typename Type> void check_round_trip(const Type& value) {
  constexpr schemacpp::EncodeOptions shortest{.numbers =
                                                  schemacpp::NumberSpelling::shortest};
  const auto text = schemacpp::encode(value);
  REQUIRE(text);
  CAPTURE(text->text);
  const auto verbatim = schemacpp::encode_verbatim(value);
  REQUIRE(verbatim);
  for (const auto& written : {text, verbatim, schemacpp::encode_pretty(value)}) {
    REQUIRE(written);
    const auto decoded = schemacpp::decode<Type>(*written);
    INFO((decoded ? "" : decoded.error().message));
    REQUIRE(decoded);
    REQUIRE(schemacpp::encode(*decoded).value().text == text->text);
    REQUIRE(schemacpp::encode(*decoded, shortest).value().text ==
            schemacpp::encode(value, shortest).value().text);
    REQUIRE((*decoded == value));
  }
  // Raw JSON comes back byte for byte.
  const auto kept = schemacpp::encode_verbatim(*schemacpp::decode<Type>(*verbatim));
  REQUIRE(kept);
  REQUIRE(kept->text == verbatim->text);
}

// Whether the rules on `value` hold, on which validate, encode_checked and decode must
// agree down to the issues.
template <typename Type> bool check_rules(const Type& value) {
  const auto text = schemacpp::encode(value);
  REQUIRE(text);
  CAPTURE(text->text);
  const auto valid = schemacpp::validate(value);
  const auto checked = schemacpp::encode_checked(value);
  const auto decoded = schemacpp::decode<Type>(*text);
  REQUIRE(checked.has_value() == valid.has_value());
  REQUIRE(decoded.has_value() == valid.has_value());
  if (valid) {
    REQUIRE(checked->text == text->text);
  } else {
    REQUIRE(checked.error().message == valid.error().message);
    REQUIRE(decoded.error().message == valid.error().message);
    REQUIRE((decoded.error().issues == valid.error().issues));
  }
  return valid.has_value();
}

// `text` with one or two of its bytes changed, added or removed. Most results are
// drawn again until they are still JSON, because only those reach the decoder.
[[nodiscard]] std::string damaged(const std::string& text, Generator& generator) {
  constexpr std::string_view bytes = R"({}[]:,"\-.eE0123456789nulltruefalse )";
  std::string result{};
  do {
    result = text;
    for (auto count = 1 + generator.below(2); count > 0; --count) {
      const auto at = generator.below(result.size());
      const char byte = bytes[generator.below(bytes.size())];
      switch (generator.below(3)) {
      case 0:
        result[at] = byte;
        break;
      case 1:
        result.insert(at, 1, byte);
        break;
      default:
        result.erase(at, 1);
        break;
      }
    }
  } while (!schemacpp::is_valid_json(result) && generator.below(8) != 0);
  return result;
}

// How often each outcome came up, so that a test that stops reaching one fails.
struct Tally {
  std::size_t accepted{};
  std::size_t rejected{};
  std::size_t not_json{};
};

} // namespace

TEST_CASE("generated values read back as they were written") {
  for (std::uint64_t seed = 1; seed <= 200; ++seed) {
    CAPTURE(seed);
    check_round_trip(Generator{seed}.make<Document>());
  }
}

TEST_CASE("validate, encode_checked and decode agree about generated values") {
  Tally tally{};
  for (std::uint64_t seed = 1; seed <= 4000; ++seed) {
    CAPTURE(seed);
    const auto value = Generator{seed}.make<Checked>();
    if (check_rules(value)) {
      ++tally.accepted;
      check_round_trip(value);
    } else {
      ++tally.rejected;
    }
  }
  CAPTURE(tally.accepted, tally.rejected);
  CHECK(tally.accepted > 200);
  CHECK(tally.rejected > 200);
}

// A damaged document is refused with a reason or is another value of the model.
TEMPLATE_TEST_CASE("a damaged document is refused or read as another value", "",
                   Document, Checked) {
  Tally tally{};
  for (std::uint64_t seed = 1; seed <= 1000; ++seed) {
    Generator generator{seed};
    auto value = generator.make<TestType>();
    while (!schemacpp::validate(value)) {
      value = generator.make<TestType>();
    }
    const auto text = damaged(schemacpp::encode(value).value().text, generator);
    CAPTURE(seed, text);
    const auto decoded = schemacpp::decode<TestType>(text);
    if (decoded) {
      ++tally.accepted;
      REQUIRE(check_rules(*decoded));
      check_round_trip(*decoded);
    } else {
      ++(decoded.error().json_error ? tally.not_json : tally.rejected);
      REQUIRE_FALSE(decoded.error().issues.empty());
      REQUIRE_FALSE(decoded.error().model_message.empty());
    }
  }
  CAPTURE(tally.accepted, tally.rejected, tally.not_json);
  CHECK(tally.accepted > 100);
  CHECK(tally.rejected > 100);
  CHECK(tally.not_json > 100);
}
