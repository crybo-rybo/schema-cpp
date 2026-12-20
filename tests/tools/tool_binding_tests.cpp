// Tool binding: free functions, namespaces, toolboxes, and typed handlers become
// BoundTools whose handlers decode, call, and encode, with or without a call
// context of the caller's choosing.

#include "mentions.hpp"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// A host's call context. Scrydantic only passes it through.
struct Session {
  std::string user{};
};

struct Position {
  std::int32_t x{};
  std::int32_t y{};
};

} // namespace

namespace grid_tools {

[[= scrydantic::tool{"Move one tile east"}]] inline Position step_east(Position from) {
  return Position{.x = from.x + 1, .y = from.y};
}

[[ = scrydantic::tool{"Add two numbers"},
   = scrydantic::name{"sum"} ]] inline std::int32_t add(std::int32_t left,
                                                        std::int32_t right) {
  return left + right;
}

[[= scrydantic::tool{"Refuse every call"}]] inline scrydantic::Status refuse() {
  return std::unexpected(scrydantic::tool_error("not today", "refused a call"));
}

} // namespace grid_tools

namespace session_tools {

[[= scrydantic::tool{"Greet the session's user"}]] inline std::string
    greet(const Session& session, std::string greeting) {
  return greeting + ", " + session.user;
}

} // namespace session_tools

namespace bad_text_tools {

struct Note {
  std::string text{};
};

[[= scrydantic::tool{"Return bytes that are not UTF-8"}]] inline std::string
    raw_bytes() {
  return std::string(1, '\xff');
}

[[= scrydantic::tool{"Return them in a member"}]] inline Note raw_member() {
  return Note{.text = std::string(1, '\xff')};
}

[[= scrydantic::tool{"Return them in a Result"}]] inline scrydantic::Result<std::string>
    raw_result() {
  return std::string(1, '\xff');
}

} // namespace bad_text_tools

namespace outline_tools {

// The optional member comes first, so decoding a Step as a whole argument object
// is the case that read_in_place() and decode_failed() exist for.
struct Step {
  std::optional<std::indirect<Step>> next;
  std::string text;
};

struct Section {
  std::vector<Section> sections;
  std::string title;
};

[[= scrydantic::tool{"Count the steps of a plan"}]] inline std::int32_t
    count_steps(Step first) {
  std::int32_t count = 1;
  for (const Step* step = &first; step->next.has_value(); step = &**step->next) {
    ++count;
  }
  return count;
}

[[= scrydantic::tool{"Nest a section under a new title"}]] inline Section
    nest(Section section, std::string title) {
  return Section{.sections = {std::move(section)}, .title = std::move(title)};
}

} // namespace outline_tools

namespace tally_tools {

template <typename Integer> struct Tally {
  std::vector<Tally> parts;
  Integer count{};
};

// Each parameter has a schema alone, but the synthesized argument object defines
// both, and long and long long spell one name. Never bound.
[[= scrydantic::tool{"Compare two tallies"}]] inline bool
    compare(Tally<long> left, Tally<long long> right) {
  return left.count == right.count;
}

} // namespace tally_tools

namespace mixer_tools {

struct Channel {
  [[= scrydantic::length{.min = 1, .max = 8}]] std::string name{};
  [[= scrydantic::range{.min = 0, .max = 11}]] std::int32_t level{};
};

[[= scrydantic::tool{"Set a channel's level"}]] inline std::int32_t
    set_level(Channel channel) {
  return channel.level;
}

[[= scrydantic::tool{"Fade one channel into another"}]] inline std::string
    crossfade(Channel from, Channel to) {
  return from.name + ">" + to.name;
}

} // namespace mixer_tools

namespace louder_tools {

// The result is a Channel too, so it is held to a Channel's constraints.
[[= scrydantic::tool{"Raise a channel's level by one"}]] inline mixer_tools::Channel
    louder(mixer_tools::Channel channel) {
  ++channel.level;
  return channel;
}

} // namespace louder_tools

namespace booking_tools {

inline scrydantic::Status is_open_city(const std::string& city) {
  if (city == "Oslo") {
    return {};
  }
  return std::unexpected(scrydantic::tool_error("must be a city with open bookings",
                                                "has no row in bookings.cities"));
}

struct Booking;
scrydantic::Status has_room(const Booking& booking);

struct[[= scrydantic::check<&has_room>]] Booking {
  [[= scrydantic::check<&is_open_city>]] std::string city{};
  [[= scrydantic::range{.min = 1}]] std::int32_t guests{};
};

inline scrydantic::Status has_room(const Booking& booking) {
  if (booking.guests <= 4) {
    return {};
  }
  return std::unexpected(scrydantic::Error{.message = "hotel 17 is full"});
}

[[= scrydantic::tool{"Book a stay"}]] inline std::string book(Booking booking) {
  return booking.city;
}

} // namespace booking_tools

namespace described_tools {

// A lone aggregate parameter is the whole argument object, so a description on
// it would describe no member, and be lost.
[[= scrydantic::tool{"Move one tile west"}]] inline Position
    step_west([[= scrydantic::description{"Where to start"}]] Position from) {
  return Position{.x = from.x - 1, .y = from.y};
}

} // namespace described_tools

namespace invalid_tools {

inline scrydantic::Status positive(const std::int32_t& value) {
  return value > 0 ? scrydantic::Status{}
                   : std::unexpected(scrydantic::tool_error("must be positive"));
}

namespace misplaced {
[[= scrydantic::tool{"Switch on"}]] inline bool switch_on() { return true; }
[[= scrydantic::tool{"Brightness"}]] inline int brightness = 3;
} // namespace misplaced

[[ = scrydantic::tool{"Turn"},
   = scrydantic::flatten ]] inline std::int32_t flattened(std::int32_t page) {
  return page + 1;
}
[[ = scrydantic::tool{"Volume"},
   = scrydantic::default_tag ]] inline std::int32_t tag_keyed(std::int32_t level) {
  return level;
}
[[
  = scrydantic::tool{"Volume"}, = scrydantic::rename_all{scrydantic::camel_case}
]] inline std::int32_t renamed(std::int32_t volume_level) {
  return volume_level;
}
[[ = scrydantic::tool{"Volume"}, = scrydantic::range{.max = 11} ]] inline std::int32_t
    constrained(std::int32_t level) {
  return level;
}
[[ = scrydantic::tool{"Order"}, = scrydantic::check<&positive> ]] inline std::int32_t
    checked(std::int32_t quantity) {
  return quantity;
}
[[ = scrydantic::tool{"Order"}, = scrydantic::validator ]] inline void validated() {}
[[
  = scrydantic::tool{"Volume"}, = scrydantic::title{"Volume"},
  = scrydantic::title{"Level"}
]] inline std::int32_t titled(std::int32_t level) {
  return level;
}
[[
  = scrydantic::tool{"Volume"},
  = scrydantic::keyword{"deprecated", "true"}
]] inline std::int32_t keyworded(std::int32_t level) {
  return level;
}
[[ = scrydantic::tool{"Volume"},
   = scrydantic::format{"uri"} ]] inline void formatted() {}
[[
  = scrydantic::tool{"Volume"}, = scrydantic::deprecated, = scrydantic::deprecated
]] inline void deprecated_tool() {}
[[ = scrydantic::tool{"Open"},
   = scrydantic::transparent ]] inline void transparent_tool() {}
[[= scrydantic::tool{"Greet"}]] inline std::string
    annotated_context([[= scrydantic::description{"Caller"}]] const Session& session,
                      std::string greeting) {
  return greeting + session.user;
}

} // namespace invalid_tools

namespace {

class Counter {
public:
  [[= scrydantic::tool{"Add to the counter"}]] std::int64_t bump(std::int64_t by) {
    total_ += by;
    return total_;
  }

  [[= scrydantic::tool{"Read the counter for a user"}]] std::string
      read(const Session& session) const {
    return session.user + ":" + std::to_string(total_);
  }

  [[nodiscard]] std::int64_t total() const noexcept { return total_; }

private:
  std::int64_t total_{};
};

[[nodiscard]] scrydantic::Json json(std::string text) {
  return scrydantic::Json{.text = std::move(text)};
}

[[nodiscard]] std::vector<std::string>
names_of(const std::vector<scrydantic::BoundTool<>>& tools) {
  std::vector<std::string> names{};
  for (const auto& tool : tools) {
    names.push_back(tool.name);
  }
  return names;
}

} // namespace

static_assert(scrydantic::Toolbox<Counter, Session>);
// Without a context, read's Session parameter is not a context at all: a lone
// aggregate parameter is the argument object the model supplies.
static_assert(scrydantic::Toolbox<Counter>);
// bump is not const.
static_assert(!scrydantic::Toolbox<const Counter, Session>);

// ---- Diagnostics -------------------------------------------------------------

namespace {

struct Area {
  int operator()(const Position& position) const { return position.x * position.y; }
};

struct TakesText {
  int operator()(const std::string& text) const {
    return static_cast<int>(text.size());
  }
};

// Area again, with a call operator that is not const: invocable only on a
// mutable object, which a handler is not.
struct MutableArea {
  int operator()(const Position& position) { return position.x * position.y; }
};

// The same handler as a mutable lambda that counts its calls in a capture, and
// as the lambda that may replace it, which keeps the count behind a pointer.
using CountingInCapture = decltype([count = 0](Position) mutable { return ++count; });
using CountingThroughPointer =
    decltype([count = std::make_shared<int>(0)](Position) { return ++*count; });

// The same, taking the context first, so that the contextual form is checked.
using GreetingInCapture =
    decltype([greeted = 0](const Session&, Position) mutable { return ++greeted; });

} // namespace

// Each diagnostic is empty exactly when its concept holds.
static_assert(scrydantic::toolbox_diagnostic<Counter, Session>().empty());
static_assert(mentions(scrydantic::toolbox_diagnostic<const Counter, Session>(),
                       "does not satisfy scrydantic::Toolbox: "));
static_assert(mentions(scrydantic::toolbox_diagnostic<const Counter, Session>(),
                       "bump"));
static_assert(scrydantic::tool_handler_diagnostic<Area, Position>().empty());
static_assert(mentions(scrydantic::tool_handler_diagnostic<TakesText, Position>(),
                       "is not invocable as"));
// A handler is called as const, so one invocable only when it is not const is
// rejected with that reason, in either form, and the const twin is accepted.
static_assert(!scrydantic::ToolHandlerFor<MutableArea, Position>);
static_assert(!scrydantic::ToolHandlerFor<CountingInCapture, Position>);
static_assert(!scrydantic::ToolHandlerFor<GreetingInCapture, Position, Session>);
static_assert(scrydantic::ToolHandlerFor<Area, Position>);
static_assert(scrydantic::ToolHandlerFor<CountingThroughPointer, Position>);
static_assert(mentions(scrydantic::tool_handler_diagnostic<MutableArea, Position>(),
                       "MutableArea is invocable only when it is not const; a "
                       "handler is called as const"));
static_assert(mentions(
    scrydantic::tool_handler_diagnostic<GreetingInCapture, Position, Session>(),
    "is invocable only when it is not const"));
// A callable that is not invocable even when it is not const keeps its reason.
static_assert(!mentions(scrydantic::tool_handler_diagnostic<TakesText, Position>(),
                        "not const"));
// An argument type that is not ToolArguments is the reason, as for the concept.
static_assert(!scrydantic::ToolHandlerFor<TakesText, std::string>);
static_assert(mentions(scrydantic::tool_handler_diagnostic<TakesText, std::string>(),
                       "does not satisfy scrydantic::ToolArguments: "));
static_assert(scrydantic::tools_diagnostic<^^grid_tools>().empty());
static_assert(scrydantic::tools_diagnostic<^^session_tools, Session>().empty());
// A function without a tool annotation does not bind, and the text names the
// call the user wrote.
static_assert(mentions(scrydantic::tools_diagnostic<^^json>(), "scrydantic::bind<^^"));
static_assert(mentions(scrydantic::tools_diagnostic<^^json>("mylib::add"),
                       "mylib::add<^^"));
// Recursive argument types bind. Parameters whose recursive types share one
// definition name do not, because they share the synthesized object's $defs.
static_assert(scrydantic::tool_arguments_diagnostic<outline_tools::Step>().empty());
static_assert(scrydantic::tools_diagnostic<^^outline_tools>().empty());
static_assert(
    scrydantic::tools_diagnostic<^^tally_tools>() ==
    "scrydantic::bind<^^tally_tools>(): tally_tools::compare has, among its "
    "parameters, the recursive types tally_tools::Tally<long long int> and "
    "tally_tools::Tally<long int>, which both map to the schema definition name "
    "\"tally_tools.Tally-int64\"");

static_assert(scrydantic::tools_diagnostic<^^described_tools>() ==
              "scrydantic::bind<^^described_tools>(): described_tools::step_west has "
              "parameter `from` carrying scrydantic::description, which applies to an "
              "argument; this parameter is the whole argument object, so annotate the "
              "members of {anonymous}::Position");

// Misplaced or disallowed annotations on tools and their context parameter.
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::misplaced>(),
                       "carries scrydantic::tool, which applies to functions"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::flattened>(),
                       "carries scrydantic::flatten, which applies to data members"));
static_assert(
    mentions(scrydantic::tools_diagnostic<^^invalid_tools::tag_keyed>(),
             "carries a codec annotation (description, tag, tag_key, default_tag, "
             "skip_null, emit_null, or ignore_unknown)"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::renamed>(),
                       "carries scrydantic::rename_all, which applies to classes and "
                       "enums"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::constrained>(),
                       "carries scrydantic::range, which applies to data members"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::checked>(),
                       "carries scrydantic::check, which applies to data members and "
                       "classes"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::validated>(),
                       "carries scrydantic::validator, which applies to validator "
                       "member functions"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::titled>(),
                       "has more than one scrydantic::title annotation"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::keyworded>(),
                       "carries scrydantic::keyword, which applies to data members "
                       "and classes"));
static_assert(mentions(scrydantic::tools_diagnostic<^^invalid_tools::formatted>(),
                       "carries scrydantic::format, which applies to data members and "
                       "classes"));
static_assert(
    mentions(scrydantic::tools_diagnostic<^^invalid_tools::deprecated_tool>(),
             R"(has more than one keyword annotation with the key "deprecated")"));
static_assert(
    mentions(scrydantic::tools_diagnostic<^^invalid_tools::transparent_tool>(),
             "carries scrydantic::transparent, which applies to class types"));
static_assert(mentions(
    scrydantic::tools_diagnostic<^^invalid_tools::annotated_context, Session>(),
    "the call context is the host's to supply"));

TEST_CASE("a namespace binds its tools in declaration order") {
  auto tools = scrydantic::bind<^^grid_tools>();

  REQUIRE(names_of(tools) == std::vector<std::string>{"step_east", "sum", "refuse"});
  CHECK(tools[0].description == "Move one tile east");
  CHECK(tools[0].input_schema.text == scrydantic::input_schema_v<Position>);
  CHECK(tools[1].input_schema.text ==
        R"({"additionalProperties":false,"properties":{"left":{"type":"integer"},)"
        R"("right":{"type":"integer"}},"required":["left","right"],"type":"object"})");
  CHECK(
      tools[2].input_schema.text ==
      R"({"additionalProperties":false,"properties":{},"required":[],"type":"object"})");

  const auto stepped = tools[0].invoke(json(R"({"x":1,"y":2})"));
  REQUIRE(stepped);
  CHECK(stepped->text == R"({"x":2,"y":2})");

  const auto sum = tools[1].invoke(json(R"({"left":2,"right":40})"));
  REQUIRE(sum);
  CHECK(sum->text == "42");
}

TEST_CASE("bound handlers report decode and handler failures as Errors") {
  auto tools = scrydantic::bind<^^grid_tools>();
  REQUIRE(tools.size() == 3);

  const auto missing = tools[1].invoke(json(R"({"left":2})"));
  REQUIRE_FALSE(missing);
  CHECK(missing.error().message == "$.right is a required member");
  CHECK(missing.error().model_message == "$.right is a required member");

  const auto malformed = tools[1].invoke(json("{"));
  REQUIRE_FALSE(malformed);
  CHECK(
      malformed.error().message ==
      "tool arguments are not valid JSON: unexpected end of input at line 1, column 2");
  CHECK(malformed.error().model_message == malformed.error().message);

  const auto refused = tools[2].invoke(json("{}"));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().stage == scrydantic::ErrorStage::handler);
  CHECK(refused.error().message == "refused a call");
  CHECK(refused.error().model_message == "not today");
}

TEST_CASE("bound handlers give the model every issue in their arguments") {
  auto tools = scrydantic::bind<^^grid_tools>();
  REQUIRE(tools.size() == 3);

  const auto sum = tools[1].invoke(json(R"({"extra":true,"left":"two"})"));
  REQUIRE_FALSE(sum);
  constexpr std::string_view listed = "$ contains unknown member \"extra\"\n"
                                      "$.left must be an integer\n"
                                      "$.right is a required member";
  CHECK(sum.error().model_message == listed);
  CHECK(sum.error().message == listed);
  CHECK(sum.error().issues == std::vector<scrydantic::Issue>{
                                  {.kind = scrydantic::IssueKind::unknown_member,
                                   .reason = R"(contains unknown member "extra")",
                                   .unknown_key = "extra"},
                                  {.kind = scrydantic::IssueKind::wrong_type,
                                   .path = {"left"},
                                   .reason = "must be an integer"},
                                  {.kind = scrydantic::IssueKind::missing_member,
                                   .path = {"right"},
                                   .reason = "is a required member"},
                              });

  // A typed handler's argument object reports the same way.
  auto handler = scrydantic::bind_handler<Position>([](Position) { return 0; });
  const auto stepped = handler(json(R"({"x":1.5,"y":null})"));
  REQUIRE_FALSE(stepped);
  CHECK(stepped.error().model_message ==
        "$.x must be an integer\n$.y must be an integer");

  // Arguments that are not JSON are one issue; the handler's own failures,
  // whether refusals or results that cannot be JSON, are none.
  const auto malformed = tools[1].invoke(json(R"({"left":1,"right":2,})"));
  REQUIRE_FALSE(malformed);
  CHECK(
      malformed.error().issues ==
      std::vector<scrydantic::Issue>{
          {.kind = scrydantic::IssueKind::invalid_json,
           .reason = "is not valid JSON: expected a string key at line 1, column 21"}});
  const auto refused = tools[2].invoke(json("{}"));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().issues.empty());
  const auto unencodable =
      scrydantic::bind<^^bad_text_tools>().front().invoke(json("{}"));
  REQUIRE_FALSE(unencodable);
  CHECK(unencodable.error().issues.empty());
}

TEST_CASE("bound handlers refuse a result that is not valid JSON") {
  constexpr std::string_view reason =
      "the value holds a string that is not valid UTF-8, so it cannot be JSON";
  const std::string invalid(1, '\xff');
  // A bound handler encodes its result as the public encoder does, so that is
  // the reference for the verdict.
  REQUIRE_FALSE(scrydantic::encode(invalid));
  REQUIRE(scrydantic::encode(invalid).error().message == reason);

  const auto check_refused = [&](const scrydantic::Result<scrydantic::Json>& result) {
    REQUIRE_FALSE(result);
    CHECK(result.error().message == reason);
    // It describes the handler's own value, so the model gets nothing from it.
    CHECK(result.error().model_message.empty());
  };

  SECTION("an annotated function") {
    auto tools = scrydantic::bind<^^bad_text_tools>();
    REQUIRE(tools.size() == 3);
    check_refused(tools[0].invoke(json("{}")));
    check_refused(tools[1].invoke(json("{}")));
    check_refused(tools[2].invoke(json("{}")));
  }
  SECTION("a typed handler returning a value") {
    auto handler =
        scrydantic::bind_handler<Position>([&](Position) { return invalid; });
    check_refused(handler(json(R"({"x":0,"y":0})")));
  }
  SECTION("a typed handler returning a Result") {
    auto handler = scrydantic::bind_handler<Position>(
        [&](Position) -> scrydantic::Result<std::string> { return invalid; });
    check_refused(handler(json(R"({"x":0,"y":0})")));
  }
  SECTION("a typed handler with a context") {
    auto handler = scrydantic::bind_handler<Position, Session>(
        [&](const Session&, Position) { return invalid; });
    check_refused(handler(Session{}, json(R"({"x":0,"y":0})")));
  }
}

TEST_CASE("bound handlers pass well-formed multi-byte text through") {
  auto handler = scrydantic::bind_handler<Position>(
      [](Position) { return std::string{"caf\xc3\xa9"}; });
  const auto result = handler(json(R"({"x":0,"y":0})"));
  REQUIRE(result);
  CHECK(result->text == "\"caf\xc3\xa9\"");
}

TEST_CASE("recursive arguments bind as a whole object and as a parameter") {
  auto tools = scrydantic::bind<^^outline_tools>();
  REQUIRE(names_of(tools) == std::vector<std::string>{"count_steps", "nest"});
  CHECK(tools[0].input_schema.text == scrydantic::input_schema_v<outline_tools::Step>);
  CHECK(tools[1].input_schema.text ==
        R"({"$defs":{"outline_tools.Section":{"additionalProperties":false,)"
        R"("properties":{"sections":{"items":{"$ref":"#/$defs/outline_tools.Section"},)"
        R"("type":"array"},"title":{"type":"string"}},"required":["sections","title"],)"
        R"("type":"object"}},"additionalProperties":false,"properties":{"section":)"
        R"({"$ref":"#/$defs/outline_tools.Section"},"title":{"type":"string"}},)"
        R"("required":["section","title"],"type":"object"})");

  const auto counted = tools[0].invoke(
      json(R"({"next":{"next":{"next":null,"text":"c"},"text":"b"},"text":"a"})"));
  REQUIRE(counted);
  CHECK(counted->text == "3");
  const auto missing =
      tools[0].invoke(json(R"({"next":{"next":{"text":"c"},"text":"b"},"text":"a"})"));
  REQUIRE_FALSE(missing);
  CHECK(missing.error().model_message == "$.next.next.next is a required member");

  const auto nested = tools[1].invoke(
      json(R"({"section":{"sections":[],"title":"inner"},"title":"outer"})"));
  REQUIRE(nested);
  CHECK(nested->text ==
        R"({"sections":[{"sections":[],"title":"inner"}],"title":"outer"})");
}

TEST_CASE("one function binds alone") {
  auto tools = scrydantic::bind<^^grid_tools::add>();
  REQUIRE(tools.size() == 1);
  CHECK(tools.front().name == "sum");
  CHECK(tools.front().description == "Add two numbers");
}

TEST_CASE("a context reaches tools that take it first and is not an argument") {
  auto tools = scrydantic::bind<^^session_tools, Session>();
  REQUIRE(tools.size() == 1);
  // The context parameter is not part of the argument object.
  CHECK(tools.front().input_schema.text ==
        R"({"additionalProperties":false,"properties":{"greeting":{"type":"string"}},)"
        R"("required":["greeting"],"type":"object"})");

  const Session session{.user = "ada"};
  const auto greeted = tools.front().invoke(session, json(R"({"greeting":"hello"})"));
  REQUIRE(greeted);
  CHECK(greeted->text == R"("hello, ada")");
}

TEST_CASE("a shared toolbox binds its member tools to the object") {
  auto counter = std::make_shared<Counter>();
  auto tools = scrydantic::bind<Session>(counter);

  REQUIRE(tools.size() == 2);
  CHECK(tools[0].name == "bump");
  CHECK(tools[1].name == "read");

  const Session session{.user = "bo"};
  REQUIRE(tools[0].invoke(session, json(R"({"by":5})")));
  REQUIRE(tools[0].invoke(session, json(R"({"by":2})")));
  CHECK(counter->total() == 7);

  const auto read = tools[1].invoke(session, json("{}"));
  REQUIRE(read);
  CHECK(read->text == R"("bo:7")");

  // The handlers share the toolbox, so it outlives the host's pointer.
  counter.reset();
  const auto again = tools[1].invoke(session, json("{}"));
  REQUIRE(again);
  CHECK(again->text == R"("bo:7")");

  CHECK(scrydantic::bind<Session>(std::shared_ptr<Counter>{}).empty());
}

TEST_CASE("typed handlers bind with and without a context") {
  auto plain = scrydantic::bind_handler<Position>(
      [](Position position) { return position.x * position.y; });
  const auto product = plain(json(R"({"x":6,"y":7})"));
  REQUIRE(product);
  CHECK(product->text == "42");

  auto acknowledging = scrydantic::bind_handler<Position, Session>(
      [](const Session& session, Position) -> scrydantic::Status {
        if (session.user.empty()) {
          return std::unexpected(scrydantic::tool_error("sign in first"));
        }
        return {};
      });
  const auto accepted = acknowledging(Session{.user = "cy"}, json(R"({"x":0,"y":0})"));
  REQUIRE(accepted);
  CHECK(accepted->text == "{}");
  const auto rejected = acknowledging(Session{}, json(R"({"x":0,"y":0})"));
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == "sign in first");
  CHECK(rejected.error().message == "sign in first");
}

// ---- Const handlers ----------------------------------------------------------

// A handler is called through a const ToolFunction, with exactly the arguments
// a host passes, and answers a Result<Json>.
static_assert(std::is_invocable_v<const scrydantic::ToolFunction<>&, scrydantic::Json>);
static_assert(std::is_same_v<
              std::invoke_result_t<const scrydantic::ToolFunction<>&, scrydantic::Json>,
              scrydantic::Result<scrydantic::Json>>);
static_assert(std::is_invocable_v<const scrydantic::ToolFunction<Session>&,
                                  const Session&, scrydantic::Json>);
static_assert(
    std::is_same_v<std::invoke_result_t<const scrydantic::ToolFunction<Session>&,
                                        const Session&, scrydantic::Json>,
                   scrydantic::Result<scrydantic::Json>>);
static_assert(
    !std::is_invocable_v<const scrydantic::ToolFunction<Session>&, scrydantic::Json>);

TEST_CASE("a const bound tool and a const table of them can be called") {
  const auto tools = scrydantic::bind<^^grid_tools>();
  REQUIRE(tools.size() == 3);
  const auto sum = tools[1].invoke(json(R"({"left":2,"right":40})"));
  REQUIRE(sum);
  CHECK(sum->text == "42");

  const scrydantic::BoundTool<Session> greeter =
      std::move(scrydantic::bind<^^session_tools, Session>().front());
  const auto greeted =
      greeter.invoke(Session{.user = "ada"}, json(R"({"greeting":"hi"})"));
  REQUIRE(greeted);
  CHECK(greeted->text == R"("hi, ada")");
}

TEST_CASE("a typed handler keeps the state its calls change outside itself") {
  SECTION("behind a reference it captures") {
    std::int32_t total = 0;
    const auto handler = scrydantic::bind_handler<Position>(
        [&total](Position position) { return total += position.x; });
    REQUIRE(handler(json(R"({"x":3,"y":0})")));
    const auto second = handler(json(R"({"x":4,"y":0})"));
    REQUIRE(second);
    CHECK(second->text == "7");
    CHECK(total == 7);
  }
  SECTION("in an atomic it shares") {
    auto calls = std::make_shared<std::atomic<std::int32_t>>(0);
    const auto handler = scrydantic::bind_handler<Position, Session>(
        [calls](const Session&, Position) { return calls->fetch_add(1) + 1; });
    REQUIRE(handler(Session{}, json(R"({"x":0,"y":0})")));
    const auto second = handler(Session{}, json(R"({"x":0,"y":0})"));
    REQUIRE(second);
    CHECK(second->text == "2");
    CHECK(calls->load() == 2);
  }
}

TEST_CASE("a const handler still changes a toolbox through a tool that is not const") {
  // bump is not const, yet it binds: the handler reaches the toolbox through the
  // pointer it shares, so its own constness does not reach the toolbox.
  auto counter = std::make_shared<Counter>();
  const auto tools = scrydantic::bind<Session>(counter);
  REQUIRE(tools.size() == 2);

  const Session session{.user = "cy"};
  REQUIRE(tools[0].invoke(session, json(R"({"by":3})")));
  const auto bumped = tools[0].invoke(session, json(R"({"by":4})"));
  REQUIRE(bumped);
  CHECK(bumped->text == "7");
  CHECK(counter->total() == 7);
}

// ---- Results -----------------------------------------------------------------

namespace {

// Copyable but not movable: the destructor suppresses the implicit move
// constructor, and the class is still an aggregate. Each destruction is counted,
// so a test sees every copy that encoding a result makes.
struct CopyOnlyResult {
  static inline int destructions = 0;
  std::vector<int> values;

  // NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): the point.
  ~CopyOnlyResult() { ++destructions; }
};

} // namespace

TEST_CASE("a handler's result is encoded where it lands, without a copy") {
  CopyOnlyResult::destructions = 0;
  const auto run = [](auto body) {
    auto handler = scrydantic::bind_handler<Position>(std::move(body));
    return handler(json(R"({"x":0,"y":0})"));
  };

  scrydantic::Result<scrydantic::Json> result{};
  SECTION("a bare value") {
    result = run([](Position) { return CopyOnlyResult{.values = {1, 2, 3}}; });
  }
  SECTION("a Result") {
    result = run([](Position) -> scrydantic::Result<CopyOnlyResult> {
      return scrydantic::Result<CopyOnlyResult>{std::in_place,
                                                std::vector<int>{1, 2, 3}};
    });
  }
  REQUIRE(result);
  CHECK(result->text == R"({"values":[1,2,3]})");
  // The one value the handler returned, and no copy of it.
  CHECK(CopyOnlyResult::destructions == 1);
}

TEST_CASE("encoding a named result reads it in place") {
  CopyOnlyResult::destructions = 0;
  SECTION("a bare value") {
    const CopyOnlyResult value{.values = {1, 2, 3}};
    const auto encoded = scrydantic::detail::encode_handler_result(value);
    REQUIRE(encoded);
    CHECK(encoded->text == R"({"values":[1,2,3]})");
    CHECK(CopyOnlyResult::destructions == 0);
  }
  SECTION("a Result passed as an rvalue") {
    scrydantic::Result<CopyOnlyResult> value{std::in_place, std::vector<int>{1, 2, 3}};
    const auto encoded = scrydantic::detail::encode_handler_result(std::move(value));
    REQUIRE(encoded);
    CHECK(encoded->text == R"({"values":[1,2,3]})");
    CHECK(CopyOnlyResult::destructions == 0);
  }
  CHECK(CopyOnlyResult::destructions == 1);
}

TEST_CASE("encoding a named failed Result leaves the caller's error in place") {
  // Mutable, so that moving from the caller's error, rather than copying it,
  // would empty the strings checked below.
  scrydantic::Result<CopyOnlyResult> value = std::unexpected(scrydantic::Error{
      .message = "application rejected arguments",
      .model_message = "rejected",
  });
  const auto encoded = scrydantic::detail::encode_handler_result(value);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == "application rejected arguments");
  CHECK(encoded.error().model_message == "rejected");
  REQUIRE_FALSE(value);
  CHECK(value.error().message == "application rejected arguments");
  CHECK(value.error().model_message == "rejected");
}

TEST_CASE("descriptors describe tools at compile time without handlers") {
  static constexpr auto grid = scrydantic::describe<^^grid_tools>();
  static_assert(grid.size() == 3);
  static_assert(grid[1].name == "sum");
  static_assert(grid[1].description == "Add two numbers");

  static constexpr auto counter = scrydantic::describe<Counter, Session>();
  static_assert(counter.size() == 2);
  static_assert(counter[1].input_schema ==
                R"({"additionalProperties":false,"properties":{},"required":[],)"
                R"("type":"object"})");
  // Without the context, read takes a Session from the model instead.
  static constexpr auto contextless = scrydantic::describe<Counter>();
  static_assert(contextless[1].input_schema == scrydantic::input_schema_v<Session>);

  const auto bound = scrydantic::bind<^^grid_tools>();
  REQUIRE(bound.size() == grid.size());
  for (std::size_t index = 0; index < grid.size(); ++index) {
    CHECK(bound[index].name == grid[index].name);
    CHECK(bound[index].description == grid[index].description);
    CHECK(bound[index].input_schema.text == grid[index].input_schema);
  }
}

TEST_CASE("a tool's argument constraints are in its schema and checked on each call") {
  auto tools = scrydantic::bind<^^mixer_tools>();
  REQUIRE(names_of(tools) == std::vector<std::string>{"set_level", "crossfade"});
  const std::string channel =
      R"({"additionalProperties":false,"properties":{"level":{"default":0,)"
      R"("maximum":11,"minimum":0,"type":"integer"},"name":{"default":"",)"
      R"("maxLength":8,"minLength":1,"type":"string"}},"required":[],)"
      R"("type":"object"})";
  CHECK(tools[0].input_schema.text == channel);
  CHECK(tools[1].input_schema.text ==
        R"({"additionalProperties":false,"properties":{"from":)" + channel +
            R"(,"to":)" + channel + R"(},"required":["from","to"],"type":"object"})");

  const auto set = tools[0].invoke(json(R"({"level":11,"name":"bass"})"));
  REQUIRE(set);
  CHECK(set->text == "11");

  const auto loud = tools[0].invoke(json(R"({"level":12,"name":""})"));
  REQUIRE_FALSE(loud);
  constexpr std::string_view listed = "$.name must have at least 1 character\n"
                                      "$.level must be at most 11";
  CHECK(loud.error().model_message == listed);
  CHECK(loud.error().message == listed);
  CHECK(loud.error().issues == std::vector<scrydantic::Issue>{
                                   {.kind = scrydantic::IssueKind::violated_constraint,
                                    .path = {"name"},
                                    .reason = "must have at least 1 character"},
                                   {.kind = scrydantic::IssueKind::violated_constraint,
                                    .path = {"level"},
                                    .reason = "must be at most 11"},
                               });

  const auto faded =
      tools[1].invoke(json(R"({"from":{"level":-1},"to":{"name":"overlong!"}})"));
  REQUIRE_FALSE(faded);
  CHECK(faded.error().model_message == "$.from.level must be at least 0\n"
                                       "$.to.name must have at most 8 characters");
}

TEST_CASE("a tool checks its arguments' constraints, and its result's") {
  auto tools = scrydantic::bind<^^louder_tools>();
  REQUIRE(tools.size() == 1);

  const auto louder = tools[0].invoke(json(R"({"level":10,"name":"bass"})"));
  REQUIRE(louder);
  CHECK(louder->text == R"({"level":11,"name":"bass"})");

  // The loudest level the tool takes is one that it cannot raise: the fault is
  // the tool's, so the host is told and the model is not.
  const auto too_loud = tools[0].invoke(json(R"({"level":11,"name":"bass"})"));
  REQUIRE_FALSE(too_loud);
  CHECK(too_loud.error().message == "result $.level must be at most 11");
  CHECK(too_loud.error().model_message.empty());
  CHECK(too_loud.error().issues.empty());

  const auto loudest = tools[0].invoke(json(R"({"level":12,"name":"bass"})"));
  REQUIRE_FALSE(loudest);
  CHECK(loudest.error().issues ==
        std::vector<scrydantic::Issue>{
            {.kind = scrydantic::IssueKind::violated_constraint,
             .path = {"level"},
             .reason = "must be at most 11"}});
}

TEST_CASE("a tool's validators reject arguments without telling the model the "
          "host's text") {
  auto tools = scrydantic::bind<^^booking_tools>();
  REQUIRE(tools.size() == 1);
  // A validator states nothing in the schema.
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("city":{"default":"","type":"string"},)"
        R"("guests":{"default":0,"minimum":1,"type":"integer"}},)"
        R"("required":[],"type":"object"})");

  const auto booked = tools[0].invoke(json(R"({"city":"Oslo","guests":2})"));
  REQUIRE(booked);
  CHECK(booked->text == R"("Oslo")");

  const auto closed = tools[0].invoke(json(R"({"city":"Bergen","guests":0})"));
  REQUIRE_FALSE(closed);
  CHECK(closed.error().model_message == "$.city must be a city with open bookings\n"
                                        "$.guests must be at least 1");
  CHECK(closed.error().message == "$.city has no row in bookings.cities\n"
                                  "$.guests must be at least 1");

  const auto full = tools[0].invoke(json(R"({"city":"Oslo","guests":9})"));
  REQUIRE_FALSE(full);
  CHECK(full.error().model_message == "$ is not valid");
  CHECK(full.error().message == "$ hotel 17 is full");
  CHECK(full.error().issues ==
        std::vector<scrydantic::Issue>{
            {.kind = scrydantic::IssueKind::failed_check, .reason = "is not valid"}});
}

TEST_CASE("invocation stages distinguish nested failures from invalid arguments") {
  using scrydantic::ErrorStage;
  struct Request {
    int action;
  };
  struct Reply {
    [[= scrydantic::range{.min = 1}]] int count;
    double rate;
  };
  int calls = 0;
  const auto run = [&calls](Request input) -> scrydantic::Result<Reply> {
    ++calls;
    if (input.action == 0) {
      return scrydantic::decode<Reply>(R"({"count":"bad","rate":1})");
    }
    if (input.action == 1) {
      return Reply{.count = 0, .rate = 1};
    }
    return Reply{.count = 1, .rate = std::numeric_limits<double>::quiet_NaN()};
  };
  const auto direct = scrydantic::bind_handler<Request>(run);
  std::vector<scrydantic::BoundTool<>> tools{};
  tools.push_back(scrydantic::make_tool<Request>("run", "Run an action", run));
  const auto set = scrydantic::ToolSet<>::make(std::move(tools));
  REQUIRE(set);
  CHECK(scrydantic::rejection("no").stage == ErrorStage::unspecified);
  const auto missing = set->invoke("none", "{}");
  REQUIRE_FALSE(missing);
  CHECK(missing.error().stage == ErrorStage::unknown_tool);
  const auto syntax = direct("{");
  REQUIRE_FALSE(syntax);
  CHECK(syntax.error().stage == ErrorStage::arguments);
  CHECK(calls == 0);

  struct Case {
    std::string_view arguments;
    ErrorStage stage;
  };
  for (const auto& [input, stage] : {
           Case{"{}", ErrorStage::arguments},
           Case{R"({"action":0})", ErrorStage::handler},
           Case{R"({"action":1})", ErrorStage::result_validation},
           Case{R"({"action":2})", ErrorStage::result_encoding},
       }) {
    const auto view = scrydantic::JsonView::parse(input);
    REQUIRE(view);
    calls = 0;
    for (const auto& result : {direct(input), direct(*view), set->invoke("run", input),
                               set->invoke("run", *view)}) {
      REQUIRE_FALSE(result);
      const auto& error = result.error();
      CHECK(error.stage == stage);
      if (stage == ErrorStage::handler) {
        REQUIRE(error.issues.size() == 1);
        CHECK(scrydantic::json_pointer(error.issues[0].path) == "/count");
        CHECK(error.issues[0].kind == scrydantic::IssueKind::wrong_type);
        // The handler's own decode describes host data the caller never sent.
        CHECK(error.model_message.empty());
        CHECK(error.message == "$.count must be an integer");
      }
      if (stage == ErrorStage::result_validation ||
          stage == ErrorStage::result_encoding) {
        CHECK(error.model_message.empty());
        CHECK_FALSE(error.message.empty());
      }
    }
    CHECK(calls == (stage == ErrorStage::arguments ? 0 : 4));
  }
}
