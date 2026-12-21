// Tool results: a handler checks what its tool returns against the constraints
// and validators of the result's type, which its output schema publishes, before
// it encodes it. A result that fails is the tool's own fault, reported to the
// host alone. Every kind of handler checks, and a result type with nothing to
// check has no check.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <memory>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The issue's example.
namespace ranged_tools {

struct Ranged {
  [[= schemacpp::range{.min = 0, .max = 10}]] int v;
};

[[= schemacpp::tool{"Out of range"}]] inline Ranged bad() { return Ranged{.v = 99}; }

} // namespace ranged_tools

namespace checked_results {

using ranged_tools::Ranged;

inline schemacpp::Status is_known_city(const std::string& city) {
  if (city == "Oslo" || city == "Lima") {
    return {};
  }
  return std::unexpected(
      schemacpp::rejection("must be a known city", "has no row in cities"));
}

struct Booking;
schemacpp::Status has_room(const Booking& booking);

struct[[= schemacpp::check<&has_room>]] Booking {
  [[= schemacpp::check<&is_known_city>]] std::string city;
  [[= schemacpp::range{.min = 1, .max = 8}]] std::int32_t guests{};
  [[= schemacpp::length{.max = 5}]] std::string note{};
};

inline schemacpp::Status has_room(const Booking& booking) {
  if (booking.city == "Lima" && booking.guests > 4) {
    return std::unexpected(schemacpp::Error{.message = "hotel 17 is full"});
  }
  return {};
}

struct Query {
  std::string city;
  std::int32_t guests{};
};

[[= schemacpp::tool{"Echo a value"}]] inline Ranged echo(int v) {
  return Ranged{.v = v};
}

[[= schemacpp::tool{"Book a stay"}]] inline Booking book(Query query) {
  return Booking{.city = std::move(query.city), .guests = query.guests, .note = ""};
}

// A Result's value is checked as a plain return is; its error is the tool's own.
[[= schemacpp::tool{"Find a stay"}]] inline schemacpp::Result<Booking>
    find(std::string city, std::int32_t guests) {
  if (city.empty()) {
    return std::unexpected(schemacpp::tool_error("name a city"));
  }
  return Booking{.city = std::move(city), .guests = guests, .note = "found it"};
}

[[= schemacpp::tool{"List some values"}]] inline std::vector<Ranged>
    list(std::vector<int> values) {
  std::vector<Ranged> listed{};
  for (const int value : values) {
    listed.push_back(Ranged{.v = value});
  }
  return listed;
}

[[= schemacpp::tool{"File a value under a key"}]] inline std::map<std::string, Ranged>
    keyed(std::string key, int v) {
  return {{std::move(key), Ranged{.v = v}}};
}

// What neither a constraint nor encoding allows: the constraint is found first.
struct Reading {
  [[= schemacpp::range{.min = 0.0}]] double level{};
  double drift{};
};

[[= schemacpp::tool{"Take a reading"}]] inline Reading measure(double level) {
  return Reading{.level = level, .drift = std::numeric_limits<double>::quiet_NaN()};
}

class Desk {
public:
  [[= schemacpp::tool{"Count the stays booked"}]] Ranged booked() {
    return Ranged{.v = ++count_};
  }

private:
  int count_{9};
};

} // namespace checked_results

namespace caller_results {

struct Caller {
  std::string user{};
};

[[= schemacpp::tool{"Echo a value to its caller"}]] inline ranged_tools::Ranged
    echo_to(const Caller& caller, int v) {
  return ranged_tools::Ranged{.v = caller.user == "ada" ? v : -1};
}

} // namespace caller_results

namespace unchecked_results {

// No constraint and no validator anywhere in it.
struct Point {
  std::int32_t x{};
  std::int32_t y{};
};

[[= schemacpp::tool{"Mirror a point"}]] inline Point mirror(Point point) {
  return Point{.x = -point.x, .y = -point.y};
}

// A pattern is the schema's alone, here as everywhere.
struct Code {
  [[= schemacpp::pattern{"^[A-Z]+$"}]] std::string text;
};

[[= schemacpp::tool{"Make a code"}]] inline Code code() { return Code{.text = "x1"}; }

} // namespace unchecked_results

namespace {

using ranged_tools::Ranged;
using schemacpp::Json;

[[nodiscard]] Json json(const std::string_view text) {
  return Json{.text = std::string{text}};
}

// A result that failed its own type: the host's text and nothing else.
void check_invalid(const schemacpp::Result<Json>& result,
                   const std::string_view message) {
  REQUIRE_FALSE(result);
  CHECK(result.error().message == message);
  CHECK(result.error().model_message.empty());
  CHECK(result.error().issues.empty());
}

[[nodiscard]] const schemacpp::BoundTool<>&
named(const std::vector<schemacpp::BoundTool<>>& tools, const std::string_view name) {
  for (const auto& tool : tools) {
    if (tool.name == name) {
      return tool;
    }
  }
  FAIL("no tool is named " << name);
  return tools.front();
}

} // namespace

static_assert(schemacpp::detail::has_checks_v<Ranged>);
static_assert(schemacpp::detail::has_checks_v<checked_results::Booking>);
static_assert(!schemacpp::detail::has_checks_v<unchecked_results::Point>);
static_assert(!schemacpp::detail::has_checks_v<unchecked_results::Code>);

TEST_CASE("a tool whose result misses its constraint fails on the host's side") {
  auto tools = schemacpp::bind<^^ranged_tools>();
  REQUIRE(tools.size() == 1);
  // The schema that the result is held to is the one the tool publishes.
  REQUIRE(tools[0].output_schema);
  CHECK(tools[0].output_schema->text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("v":{"maximum":10,"minimum":0,"type":"integer"}},)"
        R"("required":["v"],"type":"object"})");
  check_invalid(tools[0].invoke(json("{}")), "result $.v must be at most 10");
}

TEST_CASE("a tool whose result meets its constraints answers as before") {
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto echoed = named(tools, "echo").invoke(json(R"({"v":10})"));
  REQUIRE(echoed);
  CHECK(echoed->text == R"({"v":10})");
  check_invalid(named(tools, "echo").invoke(json(R"({"v":11})")),
                "result $.v must be at most 10");
  check_invalid(named(tools, "echo").invoke(json(R"({"v":-1})")),
                "result $.v must be at least 0");

  const auto booked =
      named(tools, "book").invoke(json(R"({"city":"Oslo","guests":2})"));
  REQUIRE(booked);
  CHECK(booked->text == R"({"city":"Oslo","guests":2,"note":""})");
}

TEST_CASE("a result's validators run, and the host is given their own text") {
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto& book = named(tools, "book");
  // One line for each issue, each with the reason the host is given: a
  // validator's `message` where it has one.
  check_invalid(book.invoke(json(R"({"city":"Rome","guests":9})")),
                "result $.city has no row in cities\n"
                "result $.guests must be at most 8");
  // The class's validator runs once the members are valid, as in a decode.
  check_invalid(book.invoke(json(R"({"city":"Lima","guests":5})")),
                "result $ hotel 17 is full");
}

TEST_CASE("the value of a Result is checked, and its error is passed on") {
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto& find = named(tools, "find");
  check_invalid(find.invoke(json(R"({"city":"Oslo","guests":2})")),
                "result $.note must have at most 5 characters");

  const auto refused = find.invoke(json(R"({"city":"","guests":2})"));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().model_message == "name a city");
  CHECK(refused.error().message == "name a city");
}

TEST_CASE("a result is checked wherever its type holds a constraint") {
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto listed = named(tools, "list").invoke(json(R"({"values":[1,2]})"));
  REQUIRE(listed);
  CHECK(listed->text == R"([{"v":1},{"v":2}])");
  check_invalid(named(tools, "list").invoke(json(R"({"values":[1,20,3,-4]})")),
                "result $[1].v must be at most 10\n"
                "result $[3].v must be at least 0");
  check_invalid(named(tools, "keyed").invoke(json(R"({"key":"a b","v":11})")),
                R"(result $["a b"].v must be at most 10)");
}

TEST_CASE("a result past max_issues says that the rest were not reported") {
  std::string values{"["};
  for (std::size_t made = 0; made <= schemacpp::max_issues; ++made) {
    values.append(made == 0 ? "-1" : ",-1");
  }
  values.push_back(']');
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto listed = named(tools, "list").invoke(json(R"({"values":)" + values + "}"));
  REQUIRE_FALSE(listed);
  CHECK(listed.error().message.starts_with("result $[0].v must be at least 0\n"
                                           "result $[1].v must be at least 0\n"));
  CHECK(listed.error().message.ends_with(
      "result $[63].v must be at least 0\n"
      "further issues past the first 64 were not reported"));
  CHECK(listed.error().issues.empty());
  CHECK(listed.error().truncated);
  CHECK(listed.error().stage == schemacpp::ErrorStage::result_validation);
}

TEST_CASE("a result is checked before it is encoded") {
  const auto tools = schemacpp::bind<^^checked_results>();
  const auto& measure = named(tools, "measure");
  check_invalid(measure.invoke(json(R"({"level":-1})")),
                "result $.level must be at least 0");
  // A valid result that cannot be JSON fails as it did, in encoding.
  check_invalid(measure.invoke(json(R"({"level":1})")), "$.drift must be finite");
}

TEST_CASE("every kind of handler checks its result") {
  using caller_results::Caller;

  SECTION("a tool that takes a context") {
    const auto tools = schemacpp::bind<^^caller_results::echo_to, Caller>();
    REQUIRE(tools.size() == 1);
    const auto echoed = tools[0].invoke(Caller{.user = "ada"}, json(R"({"v":3})"));
    REQUIRE(echoed);
    CHECK(echoed->text == R"({"v":3})");
    check_invalid(tools[0].invoke(Caller{.user = "eve"}, json(R"({"v":3})")),
                  "result $.v must be at least 0");
  }
  SECTION("a toolbox's member function") {
    const auto tools = schemacpp::bind(std::make_shared<checked_results::Desk>());
    REQUIRE(tools.size() == 1);
    const auto tenth = tools[0].invoke(json("{}"));
    REQUIRE(tenth);
    CHECK(tenth->text == R"({"v":10})");
    check_invalid(tools[0].invoke(json("{}")), "result $.v must be at most 10");
  }
  SECTION("a typed handler returning a value") {
    const auto handler = schemacpp::bind_handler<Ranged>(
        [](Ranged value) { return Ranged{value.v + 1}; });
    const auto raised = handler(json(R"({"v":9})"));
    REQUIRE(raised);
    CHECK(raised->text == R"({"v":10})");
    check_invalid(handler(json(R"({"v":10})")), "result $.v must be at most 10");
  }
  SECTION("a typed handler returning a Result") {
    const auto handler = schemacpp::bind_handler<Ranged>(
        [](Ranged value) -> schemacpp::Result<Ranged> { return Ranged{value.v + 1}; });
    check_invalid(handler(json(R"({"v":10})")), "result $.v must be at most 10");
  }
  SECTION("a typed handler with a context") {
    const auto handler = schemacpp::bind_handler<Ranged, Caller>(
        [](const Caller&, Ranged value) { return Ranged{value.v - 1}; });
    check_invalid(handler(Caller{}, json(R"({"v":0})")),
                  "result $.v must be at least 0");
  }
  SECTION("a tool set") {
    const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^ranged_tools>());
    REQUIRE(set);
    check_invalid(set->invoke("bad", json("{}")), "result $.v must be at most 10");
  }
}

TEST_CASE("a result type with nothing to check is encoded as it is") {
  const auto tools = schemacpp::bind<^^unchecked_results>();
  const auto mirrored = named(tools, "mirror").invoke(json(R"({"x":1,"y":-2})"));
  REQUIRE(mirrored);
  CHECK(mirrored->text == R"({"x":-1,"y":2})");
  const auto code = named(tools, "code").invoke(json("{}"));
  REQUIRE(code);
  CHECK(code->text == R"({"text":"x1"})");
}

TEST_CASE("a custom executor encodes results exactly like a bound tool") {
  using schemacpp::encode_tool_result;
  using schemacpp::ErrorStage;
  const auto plain = encode_tool_result(ranged_tools::Ranged{.v = 4});
  REQUIRE(plain);
  CHECK(plain->text == R"({"v":4})");
  const schemacpp::Result<schemacpp::Json> raw{schemacpp::Json{.text = " [ 1 ] "}};
  const auto verbatim = encode_tool_result(raw);
  REQUIRE(verbatim);
  CHECK(verbatim->text == raw->text);
  const auto ack = encode_tool_result();
  const auto status = encode_tool_result(schemacpp::Status{});
  REQUIRE(ack);
  REQUIRE(status);
  CHECK(ack->text == "{}");
  CHECK(status->text == ack->text);

  const auto refused =
      encode_tool_result(schemacpp::Status{schemacpp::fail("no", "private")});
  REQUIRE_FALSE(refused);
  CHECK(refused.error().stage == ErrorStage::handler);
  CHECK(refused.error().model_message == "no");
  CHECK(refused.error().message == "private");
  const auto invalid =
      encode_tool_result(schemacpp::Result<ranged_tools::Ranged>{ranged_tools::bad()});
  const auto bound = schemacpp::bind<^^ranged_tools::bad>().front().invoke("{}");
  REQUIRE_FALSE(invalid);
  REQUIRE_FALSE(bound);
  CHECK(invalid.error().stage == ErrorStage::result_validation);
  CHECK(invalid.error().message == bound.error().message);
  CHECK(invalid.error().model_message.empty());
  const auto malformed = encode_tool_result(schemacpp::Json{.text = "{"});
  REQUIRE_FALSE(malformed);
  CHECK(malformed.error().stage == ErrorStage::result_encoding);
  CHECK(malformed.error().model_message.empty());
}

namespace counted_adapter {

class Token {
public:
  explicit Token(std::string text) : text_{std::move(text)} {}
  [[nodiscard]] const std::string& text() const { return text_; }

private:
  std::string text_;
};

struct[[= schemacpp::transparent]] TokenWire {
  [[= schemacpp::length{.min = 2}]] std::string text;
};

inline int to_wire_calls = 0;

} // namespace counted_adapter

template <> struct schemacpp::adapter<counted_adapter::Token> {
  using wire_type = counted_adapter::TokenWire;

  static schemacpp::Result<counted_adapter::Token> from_wire(wire_type wire) {
    return counted_adapter::Token{std::move(wire.text)};
  }

  static schemacpp::Result<wire_type> to_wire(const counted_adapter::Token& value) {
    ++counted_adapter::to_wire_calls;
    if (value.text() == "bad") {
      return schemacpp::fail("cannot export", "private token");
    }
    return wire_type{.text = value.text()};
  }
};

TEST_CASE("adapted tool results invoke to_wire once and preserve validation stage") {
  counted_adapter::to_wire_calls = 0;
  const auto ok = schemacpp::encode_tool_result(counted_adapter::Token{"ok"});
  REQUIRE(ok);
  CHECK(ok->text == R"("ok")");
  CHECK(counted_adapter::to_wire_calls == 1);

  counted_adapter::to_wire_calls = 0;
  const auto short_wire = schemacpp::encode_tool_result(counted_adapter::Token{"x"});
  REQUIRE_FALSE(short_wire);
  CHECK(short_wire.error().stage == schemacpp::ErrorStage::result_validation);
  CHECK(short_wire.error().message == "result $ must have at least 2 characters");
  CHECK(counted_adapter::to_wire_calls == 1);

  counted_adapter::to_wire_calls = 0;
  const auto refused = schemacpp::encode_tool_result(counted_adapter::Token{"bad"});
  REQUIRE_FALSE(refused);
  CHECK(refused.error().stage == schemacpp::ErrorStage::result_validation);
  CHECK(refused.error().message == "result $ private token");
  CHECK(counted_adapter::to_wire_calls == 1);
}
