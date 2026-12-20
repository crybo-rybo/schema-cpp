// Append into a reusable buffer while preserving both spellings and error paths.
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <flat_map>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/codec.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

struct Event {
  std::string label;
  scrydantic::Json payload;
};

struct[[ = scrydantic::skip_null, = scrydantic::tag{"event"} ]] Sparse {
  std::optional<int> a;
  std::optional<int> z;
};

struct Node {
  std::optional<std::indirect<Node>> next{};
};

void check_rollback(const auto& value, const std::string_view message) {
  std::string buffer{"prefix"};
  const auto canonical = scrydantic::encode_into(value, buffer);
  REQUIRE_FALSE(canonical);
  CHECK(buffer == "prefix");
  CHECK(canonical.error().message == message);
  CHECK(canonical.error().model_message.empty());

  const auto verbatim = scrydantic::encode_verbatim_into(value, buffer);
  REQUIRE_FALSE(verbatim);
  CHECK(buffer == "prefix");
  CHECK(verbatim.error().message == message);
  CHECK(verbatim.error().model_message.empty());
}

} // namespace

TEST_CASE("encode_pretty indents canonical model and raw JSON output") {
  const Event event{.label = "Ada", .payload = {.text = R"({"z":[],"a":1.50})"}};
  const auto pretty = scrydantic::encode_pretty(event);
  REQUIRE(pretty);
  CHECK(pretty->text == R"({
  "label": "Ada",
  "payload": {
    "a": 1.5,
    "z": []
  }
})");
  CHECK(scrydantic::compact_json(pretty->text) == scrydantic::encode(event)->text);
  CHECK(scrydantic::encode_pretty(std::vector{1, 2}, 4)->text == "[\n    1,\n    2\n]");
  const auto invalid =
      scrydantic::encode_pretty(Event{.label = "", .payload = {.text = "{"}});
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().message == "$.payload is not valid JSON");
}

TEST_CASE("encode_into appends a value with the chosen spelling and reuses capacity") {
  const Event event{.label = "A", .payload = {.text = R"( { "z": 1, "a": 2 } )"}};
  std::string buffer{"["};
  buffer.reserve(256);
  const auto capacity = buffer.capacity();
  REQUIRE(scrydantic::encode_into(event, buffer));
  CHECK(buffer == R"([{"label":"A","payload":{"a":2,"z":1}})");
  buffer += ',';
  REQUIRE(scrydantic::encode_verbatim_into(event, buffer));
  buffer += ']';
  CHECK(buffer == "[" + scrydantic::encode(event)->text + "," +
                      scrydantic::encode_verbatim(event)->text + "]");
  buffer.clear();
  REQUIRE(scrydantic::encode_into(event, buffer));
  CHECK(buffer == scrydantic::encode(event)->text);
  CHECK(buffer.capacity() == capacity);
}

TEST_CASE("tag and comma placement follows whichever optional members are present") {
  const auto check = [](const Sparse& sparse, const std::string_view plain,
                        const std::string_view tagged) {
    std::string buffer{};
    REQUIRE(scrydantic::encode_into(sparse, buffer));
    CHECK(buffer == plain);
    buffer.clear();
    REQUIRE(scrydantic::encode_into(std::variant<Sparse>{sparse}, buffer));
    CHECK(buffer == tagged);
  };
  check({}, "{}", R"({"type":"event"})");
  check({1, {}}, R"({"a":1})", R"({"a":1,"type":"event"})");
  check({{}, 2}, R"({"z":2})", R"({"type":"event","z":2})");
  check({1, 2}, R"({"a":1,"z":2})", R"({"a":1,"type":"event","z":2})");
}

TEST_CASE("both append writers restore the prefix on a late encoding failure") {
  const std::map<std::string, std::vector<double>> floats{
      {"scores", {1, 2, std::numeric_limits<double>::quiet_NaN()}}};
  check_rollback(floats, "$.scores[2] must be finite");
  check_rollback(
      std::vector<std::string>{std::string(128, 'a'), "\xff"},
      "the value holds a string that is not valid UTF-8, so it cannot be JSON");
  check_rollback(Event{.label = "event", .payload = {.text = "[42"}},
                 "$.payload is not valid JSON");
  const auto depth = scrydantic::max_json_depth;
  check_rollback(
      Event{.label = "event",
            .payload = {.text = std::string(depth, '[') + std::string(depth, ']')}},
      "the value nests arrays and objects more than 256 deep, so it cannot be JSON");
  Node tree{};
  std::string path{"$"};
  for (std::size_t i = 0; i < depth; ++i) {
    tree = Node{.next = std::indirect{std::move(tree)}};
    path += ".next";
  }
  check_rollback(tree, path + " is an array or object nested more than 256 deep, so "
                              "the value cannot be JSON");
}

TEST_CASE("an append reads aliased strings and views before growing the buffer") {
  std::string self{"short"};
  REQUIRE(scrydantic::encode_into(self, self));
  CHECK(self == R"(short"short")");

  Event event{.label = std::string(100, 'x'), .payload = {.text = "[ 1 ]"}};
  const auto expected = event.payload.text + scrydantic::encode_verbatim(event)->text;
  REQUIRE(scrydantic::encode_verbatim_into(event, event.payload.text));
  CHECK(event.payload.text == expected);

  struct Borrowed {
    std::string first;
    std::vector<std::optional<std::string_view>> last;
  };
  std::string buffer(64, 'a');
  const Borrowed borrowed{.first = std::string(128, 'x'),
                          .last = {std::string_view{buffer}.substr(3, 42)}};
  const auto appended = buffer + scrydantic::encode(borrowed)->text;
  REQUIRE(scrydantic::encode_into(borrowed, buffer));
  CHECK(buffer == appended);

  struct[[= scrydantic::transparent]] Label {
    std::string_view text;
  };
  std::string name{"Ada"};
  const std::map<std::string, Label> labels{{"label", Label{name}}};
  REQUIRE(scrydantic::encode_into(labels, name));
  CHECK(name == R"(Ada{"label":"Ada"})");

  // A flat map's key storage survives the move, so a caller can still hold
  // the destination as a reference to one of its keys.
  for (const auto verbatim : {false, true}) {
    std::vector<std::string> keys{"x"};
    auto& key = keys.front();
    std::flat_map<std::string, int> keyed(std::sorted_unique, std::move(keys),
                                          std::vector<int>{1});
    REQUIRE(std::addressof(keyed.keys().front()) == std::addressof(key));
    const auto separate = verbatim ? scrydantic::encode_verbatim(keyed)->text
                                   : scrydantic::encode(keyed)->text;
    const auto prefixed = key + separate;
    const auto status = verbatim ? scrydantic::encode_verbatim_into(keyed, key)
                                 : scrydantic::encode_into(keyed, key);
    REQUIRE(status);
    CHECK(key == prefixed);
    CHECK(key == R"(x{"x":1})");
  }

  scrydantic::Json invalid{.text = "[1"};
  const auto status = scrydantic::encode_into(invalid, invalid.text);
  REQUIRE_FALSE(status);
  CHECK(invalid.text == "[1");
  CHECK(status.error().message == "$ is not valid JSON");
}
