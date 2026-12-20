// Exercise reflected name lookup across declaration order, custom names and misses.
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <variant>

namespace lookup {

enum class[[= scrydantic::rename_all{scrydantic::kebab_case}]] Color {
  pale_blue,
  light_red,
  green,
  red[[= scrydantic::name{"red!"}]],
  blue,
  pale_green,
  deep_blue,
  deep_green,
  yellow,
  black,
  white,
  grey
};

static_assert(scrydantic::detail::find_enumerator<Color>("red!") == Color::red);
static_assert(!scrydantic::detail::find_enumerator<Color>("red"));

struct[[ = scrydantic::tag{"zz"}, = scrydantic::default_tag ]] Z {};
struct[[= scrydantic::tag{"fa"}]] F {};
struct[[= scrydantic::tag{"ab"}]] A {};
struct[[= scrydantic::tag{"ga"}]] G {};
struct[[= scrydantic::tag{"da"}]] D {};
struct[[= scrydantic::tag{"ca"}]] C {};
struct[[= scrydantic::tag{"ea"}]] E {};
struct[[= scrydantic::tag{"ia"}]] I {};
struct[[= scrydantic::tag{"ba"}]] B {};
struct[[= scrydantic::tag{"ha"}]] H {};
struct[[= scrydantic::tag{"ja"}]] J {};
struct[[= scrydantic::tag{"ka"}]] K {};
struct[[= scrydantic::tag{"la"}]] L {};
struct[[= scrydantic::tag{"ma"}]] M {};
struct[[= scrydantic::tag{"na"}]] N {};
struct[[= scrydantic::tag{"oa"}]] O {};
struct[[= scrydantic::tag{"pa"}]] P {};
using Item = std::variant<Z, F, A, G, int, D, C, E, I, B, H, J, K, L, M, N, O, P>;

// Scrydantic-owned annotations need an explicit target, including new ones.
// The naming rule alone is not a rename_all annotation.
struct[[= scrydantic::camel_case]] Misplaced {};
struct MisplacedMember {
  [[= scrydantic::camel_case]] int value;
};
[[ = scrydantic::tool{"Test"}, = scrydantic::camel_case ]] inline void misplaced() {}

} // namespace lookup

TEST_CASE("Scrydantic annotations require an explicit target") {
  using namespace lookup;
  CHECK(scrydantic::supported_value_diagnostic<Misplaced>().contains(
      "scrydantic::naming_rule"));
  CHECK(scrydantic::decodable_diagnostic<MisplacedMember>().contains(
      "scrydantic::naming_rule"));
  CHECK(
      scrydantic::tools_diagnostic<^^misplaced>().contains("scrydantic::naming_rule"));
}

TEST_CASE(
    "enum lookup respects custom names and reports all names in declaration order") {
  using lookup::Color;
  constexpr std::array names{"pale-blue", "light-red",  "green",     "red!",
                             "blue",      "pale-green", "deep-blue", "deep-green",
                             "yellow",    "black",      "white",     "grey"};
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto decoded = scrydantic::decode<Color>("\"" + std::string{names[i]} + "\"");
    REQUIRE(decoded);
    CHECK(*decoded == static_cast<Color>(i));
  }
  const auto rejected = scrydantic::decode<Color>(R"("grey!")");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message ==
        "$ is not a declared enumerator; must be one of: pale-blue, light-red, green, "
        "red!, blue, pale-green, deep-blue, deep-green, yellow, black, white, grey");
}

TEST_CASE("tag lookup handles mixed alternatives, default tags and unknown spellings") {
  using lookup::Item;
  constexpr std::array names{"zz", "fa", "ab", "ga", "",   "da", "ca", "ea", "ia",
                             "ba", "ha", "ja", "ka", "la", "ma", "na", "oa", "pa"};
  for (std::size_t i = 0; i < names.size(); ++i) {
    std::string json = i == 4 ? "42" : "{\"type\":\"" + std::string{names[i]} + "\"}";
    const auto decoded = scrydantic::decode<Item>(json);
    REQUIRE(decoded);
    CHECK(decoded->index() == i);
  }
  const auto plain = scrydantic::decode<Item>("{}");
  REQUIRE(plain);
  CHECK(std::holds_alternative<lookup::Z>(*plain));
  const auto rejected = scrydantic::decode<Item>(R"({"type":"za"})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$.type must be one of: zz, fa, ab, ga, da, ca, "
                                    "ea, ia, ba, ha, ja, ka, la, ma, na, oa, pa");
}
