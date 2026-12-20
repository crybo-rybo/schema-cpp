// Internal state stays in the domain model and out of the reflected contract.
#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace internal_tests {

class Cache {
public:
  explicit Cache(int value) : value_{value} {}
  int value() const { return value_; }

private:
  int value_{};
};

struct Session {
  int id;
  [[= scrydantic::skip]] Cache cache{7};
  [[= scrydantic::skip]] std::chrono::steady_clock::time_point timestamp{};
  std::string user;
};

struct Nested {
  [[= scrydantic::flatten]] Session session;
  [[= scrydantic::skip]] std::string secret = "internal";
};

struct Local {
  [[= scrydantic::skip]] int internal = 1;
  int visible = 2;
};

struct Missing {
  [[= scrydantic::skip]] int value;
};

struct Conflict {
  [[ = scrydantic::skip, = scrydantic::range{.min = 1} ]] int value = 0;
};

struct HiddenGroup {
  [[ = scrydantic::skip, = scrydantic::flatten ]] Local local{};
};

struct[[= scrydantic::transparent]] HiddenWrapper {
  [[= scrydantic::skip]] int value{};
};

struct OnlyInternal {
  [[= scrydantic::skip]] int private_state = 1;
};

template <typename Type>
concept HasCache = requires(Type value) { value.cache; };

static_assert(!scrydantic::SupportedValue<Cache>);
static_assert(scrydantic::SupportedValue<Nested>);
static_assert(!scrydantic::SupportedValue<Missing>);
static_assert(!scrydantic::Encodable<Conflict>);
static_assert(!scrydantic::Decodable<HiddenGroup>);
static_assert(!scrydantic::SupportedValue<HiddenWrapper>);
static_assert(scrydantic::keys_v<Nested> ==
              std::array<std::string_view, 2>{"id", "user"});
static_assert(scrydantic::fields_v<Nested>.size() == 2);
static_assert(!mentions(scrydantic::schema_v<Nested>, "cache"));
static_assert(!mentions(scrydantic::input_schema_v<Nested>, "secret"));
static_assert(mentions(scrydantic::schema_v<Local>, R"("default":2)"));
static_assert(!HasCache<scrydantic::patch_t<Session>>);
static_assert(scrydantic::keys_v<scrydantic::patch_t<Nested>> ==
              scrydantic::keys_v<Nested>);
static_assert(scrydantic::keys_v<OnlyInternal>.empty());

TEST_CASE("skip preserves defaulted non-serializable state without publishing a key") {
  auto decoded = scrydantic::decode<Nested>(R"({"user":"Ada","id":3})");
  REQUIRE(decoded);
  CHECK(decoded->session.cache.value() == 7);
  CHECK(decoded->secret == "internal");
  decoded->secret = "\xff";
  REQUIRE(scrydantic::validate(*decoded));
  CHECK(scrydantic::encode(*decoded)->text == R"({"id":3,"user":"Ada"})");

  std::vector<std::string_view> names;
  scrydantic::for_each_field(
      *decoded, [&](const auto& field, const auto&) { names.push_back(field.key); });
  CHECK(names == std::vector<std::string_view>{"id", "user"});
  CHECK_FALSE(scrydantic::decode<Nested>(R"({"id":3,"user":"Ada","cache":1})"));
  CHECK(scrydantic::encode(OnlyInternal{})->text == "{}");
  CHECK(scrydantic::decode<OnlyInternal>("{}")->private_state == 1);
}

TEST_CASE("generated updates neither read nor overwrite skipped members") {
  Session before{.id = 1, .cache = Cache{42}, .user = "Ada"};
  Session after{.id = 2, .cache = Cache{90}, .user = "Ada"};
  auto patch = scrydantic::diff(before, after);
  CHECK(scrydantic::encode(patch)->text == R"({"id":2})");
  REQUIRE(scrydantic::apply_patch(before, patch));
  CHECK(before.cache.value() == 42);
  CHECK(before.id == 2);
  CHECK_FALSE(scrydantic::decode<scrydantic::patch_t<Session>>(R"({"cache":1})"));
}

} // namespace internal_tests
} // namespace
