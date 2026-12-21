#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <limits>
#include <map>
#include <schemacpp/codec.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
enum class Flag : bool { off, on };
struct Token {
  Token() = default;
  Token(Token&&) = default;
  Token& operator=(Token&&) = default;
};
struct Row {
  int id;
  [[= schemacpp::skip]] Token token{};
};
static_assert(std::is_trivially_copyable_v<Row> && !std::is_copy_constructible_v<Row>);
static_assert(schemacpp::Decodable<std::vector<Row>>);

TEST_CASE("dense enum names support a bool underlying type") {
  STATIC_REQUIRE(schemacpp::enumerator_name(Flag::on) == "on");
  CHECK(schemacpp::encode(Flag::off)->text == R"("off")");
  CHECK(schemacpp::decode<Flag>(R"("on")") == Flag::on);
}

TEST_CASE("vector fast paths accept trivially copyable move-only elements") {
  constexpr auto text = R"([{"id":1}])";
  const auto parsed = schemacpp::JsonView::parse(text);
  REQUIRE(parsed);
  const auto from_text = schemacpp::decode<std::vector<Row>>(text);
  const auto from_view = schemacpp::decode<std::vector<Row>>(*parsed);
  REQUIRE(from_text);
  REQUIRE(from_view);
  CHECK(from_text->at(0).id == 1);
  CHECK(from_view->at(0).id == 1);
}

TEST_CASE("tuple and pair references may alias the output buffer") {
  for (const std::size_t size : {3U, 4096U}) {
    const std::string original(size, 'x');
    auto out = original;
    REQUIRE(schemacpp::encode_into(std::tie(out), out));
    CHECK(out == original + "[\"" + original + "\"]");
    out = original;
    REQUIRE(schemacpp::encode_verbatim_into(std::pair<int, const std::string&>{1, out},
                                            out));
    CHECK(out == original + "[1,\"" + original + "\"]");
    out = original;
    REQUIRE(schemacpp::encode_checked_into(std::tie(out), out));
    CHECK(out == original + "[\"" + original + "\"]");
  }
}

TEST_CASE("pretty appends reuse capacity and restore the prefix on error") {
  std::string out = "prefix";
  out.reserve(4096);
  const auto capacity = out.capacity();
  REQUIRE(schemacpp::encode_pretty_into(std::tie(out), out, 2));
  CHECK(out == "prefix[\n  \"prefix\"\n]");
  CHECK(out.capacity() == capacity);
  const auto previous = out;
  CHECK_FALSE(
      schemacpp::encode_pretty_into(std::numeric_limits<double>::infinity(), out));
  CHECK(out == previous);
  CHECK_THROWS_AS(schemacpp::encode_pretty_into(std::array{1}, out, std::string::npos),
                  std::length_error);
  CHECK(out == previous);
}

struct Child {
  [[= schemacpp::default_on_error]] int a = 42;
};
struct[[= schemacpp::transparent]] Wrapper {
  Child child{91};
};
struct[[= schemacpp::transparent]] WrappedArray {
  std::array<Child, 1> children{Child{91}};
};
TEST_CASE("transparent decoding initializes the child as a standalone value") {
  STATIC_REQUIRE(schemacpp::detail::can_stream_decode_v<Wrapper>);
  const auto object = schemacpp::JsonView::parse("{}");
  const auto array = schemacpp::JsonView::parse("[{}]");
  REQUIRE(object);
  REQUIRE(array);
  CHECK(schemacpp::decode<Wrapper>("{}")->child.a == 42);
  CHECK(schemacpp::decode<Wrapper>(*object)->child.a == 42);
  CHECK(schemacpp::decode<WrappedArray>("[{}]")->children[0].a == 42);
  CHECK(schemacpp::decode<WrappedArray>(*array)->children[0].a == 42);
}

int initializations{};
struct Counter {
  int x = ++initializations;
};
struct Fallback {
  [[= schemacpp::default_on_error]] int a = 99;
  Counter b{};
};
TEST_CASE("speculative decoding never repeats runtime initializers") {
  constexpr auto bad = R"({"a":"bad"})";
  initializations = 0;
  const auto recovered = schemacpp::decode<Fallback>(bad);
  REQUIRE(recovered);
  CHECK(recovered->a == 99);
  CHECK(recovered->b.x == 1);
  CHECK(initializations == 1);
  initializations = 0;
  const auto view = schemacpp::JsonView::parse(bad);
  REQUIRE(view);
  int calls = 0;
  REQUIRE(schemacpp::decode<Fallback>(*view, {},
                                      [&](const schemacpp::Error&) { ++calls; }));
  CHECK(calls == 1);
  CHECK(initializations == 1);
  initializations = 0;
  CHECK_FALSE(schemacpp::decode<std::vector<Counter>>(R"([{"z":1}])"));
  CHECK(initializations == 1);
  initializations = 0;
  CHECK_FALSE(schemacpp::decode<Counter>("{"));
  CHECK(initializations == 0);
}

TEST_CASE("a large fixed row does not multiply speculative allocation") {
  using Items = std::vector<std::array<int, 4096>>;
  const std::string text = schemacpp::encode(Items(1))->text;
  const auto rows = schemacpp::decode<Items>(text);
  REQUIRE(rows);
  REQUIRE(rows->size() == 1);
  CHECK(rows->capacity() * sizeof(Items::value_type) <= 128U * 1024U);
}

TEST_CASE("a large first item does not determine every encoded item size") {
  std::vector<std::string> values(1024);
  values.front().assign(65536, 'x');
  std::map<std::string, std::string> entries;
  for (std::size_t i = 0; i < values.size(); ++i) {
    entries.emplace(std::to_string(i), values[i]);
  }
  CHECK(schemacpp::encode(values)->text.capacity() < 1024U * 1024U);
  CHECK(schemacpp::encode(entries)->text.capacity() < 1024U * 1024U);
}

TEST_CASE("mutated JSON matches parsed-view values and diagnostics") {
  using Model = std::vector<Child>;
  STATIC_REQUIRE(schemacpp::detail::can_stream_decode_v<Model>);
  const std::string seed = R"([{"a":10},{},{"\u0061":-2}])";
  for (std::size_t pos = 0; pos < seed.size(); ++pos) {
    for (char byte : std::string_view{"0a1-+e[]{}\":,\\ \t"}) {
      auto text = seed;
      text[pos] = byte;
      CAPTURE(text);
      const auto decoded = schemacpp::decode<Model>(text);
      const auto parsed = schemacpp::JsonView::parse(text);
      if (!parsed) {
        REQUIRE_FALSE(decoded);
        CHECK(decoded.error().json_error == parsed.error().json_error);
        CHECK(decoded.error().location == parsed.error().location);
        continue;
      }
      std::vector<schemacpp::Error> text_recoveries;
      std::vector<schemacpp::Error> view_recoveries;
      const auto recovered = schemacpp::decode<Model>(
          text, {}, [&](const auto& error) { text_recoveries.push_back(error); });
      const auto viewed = schemacpp::decode<Model>(
          *parsed, {}, [&](const auto& error) { view_recoveries.push_back(error); });
      CHECK(text_recoveries == view_recoveries);
      REQUIRE(recovered.has_value() == viewed.has_value());
      REQUIRE(decoded.has_value() == viewed.has_value());
      if (decoded) {
        const auto expected = schemacpp::encode(*viewed)->text;
        CHECK(schemacpp::encode(*decoded)->text == expected);
        CHECK(schemacpp::encode(*recovered)->text == expected);
      } else {
        CHECK(decoded.error() == viewed.error());
        CHECK(recovered.error() == viewed.error());
      }
    }
  }
}
} // namespace
