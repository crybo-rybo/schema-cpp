// Tool sets: bound tools gathered under unique names, looked up and called by
// name, with the refusal a model receives for a name it was not given.

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// A host's call context. schemacpp only passes it through.
struct Session {
  std::string user{};
};

} // namespace

// Declared out of name order, so a list in set order differs from a sorted one.
namespace room_tools {

[[= schemacpp::tool{"Look around the room"}]] inline std::string look() {
  return "a quiet room";
}

[[= schemacpp::tool{"Walk some steps"}]] inline std::int32_t walk(std::int32_t steps) {
  return steps;
}

[[= schemacpp::tool{"Eat something"}]] inline schemacpp::Status eat(std::string food) {
  return std::unexpected(schemacpp::tool_error("not hungry", "refused " + food));
}

} // namespace room_tools

namespace guest_tools {

[[= schemacpp::tool{"Greet the session's user"}]] inline std::string
    greet(const Session& session, std::string greeting) {
  return greeting + ", " + session.user;
}

} // namespace guest_tools

namespace {

class Counter {
public:
  [[= schemacpp::tool{"Add to the counter"}]] std::int64_t bump(std::int64_t by) {
    total_ += by;
    return total_;
  }

  [[nodiscard]] std::int64_t total() const noexcept { return total_; }

private:
  std::int64_t total_{};
};

// The argument object of a tool that takes none.
struct NoArguments {};

[[nodiscard]] schemacpp::Json json(std::string text) {
  return schemacpp::Json{.text = std::move(text)};
}

// A tool built by hand, which answers its own name.
[[nodiscard]] schemacpp::BoundTool<> named(std::string name) {
  schemacpp::BoundTool<> tool{.name = name};
  tool.invoke = [name = std::move(name)](
                    const schemacpp::Json&) -> schemacpp::Result<schemacpp::Json> {
    return schemacpp::Json{.text = schemacpp::escape_json_string(name)};
  };
  return tool;
}

[[nodiscard]] schemacpp::ToolSet<> room_set() {
  auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^room_tools>());
  REQUIRE(set);
  return std::move(*set);
}

template <typename Context>
[[nodiscard]] std::vector<std::string>
names_of(const schemacpp::ToolSet<Context>& set) {
  std::vector<std::string> names{};
  for (const auto& tool : set.tools()) {
    names.push_back(tool.name);
  }
  return names;
}

// Whether a `Set` lvalue can call a tool with `Arguments` after the name. A
// concept, because outside a template an invalid call in a requires-expression
// is an error rather than false.
template <typename Set, typename... Arguments>
concept invocable_by_name = requires(Set& set, Arguments&&... arguments) {
  set.invoke(std::string_view{}, std::forward<Arguments>(arguments)...);
};

} // namespace

// A set owns move-only handlers, and says so.
static_assert(!std::is_copy_constructible_v<schemacpp::ToolSet<>>);
static_assert(!std::is_copy_assignable_v<schemacpp::ToolSet<>>);
static_assert(std::is_nothrow_move_constructible_v<schemacpp::ToolSet<Session>>);
static_assert(std::is_nothrow_move_assignable_v<schemacpp::ToolSet<Session>>);
// A set calls its tools with exactly the context they take, and a const set
// calls them as well as a mutable one does.
static_assert(invocable_by_name<schemacpp::ToolSet<>, schemacpp::Json>);
static_assert(
    !invocable_by_name<schemacpp::ToolSet<>, const Session&, schemacpp::Json>);
static_assert(
    invocable_by_name<schemacpp::ToolSet<Session>, const Session&, schemacpp::Json>);
static_assert(!invocable_by_name<schemacpp::ToolSet<Session>, schemacpp::Json>);
static_assert(invocable_by_name<const schemacpp::ToolSet<>, schemacpp::Json>);
static_assert(invocable_by_name<const schemacpp::ToolSet<Session>, const Session&,
                                schemacpp::Json>);
static_assert(!invocable_by_name<const schemacpp::ToolSet<Session>, schemacpp::Json>);
// Giving the tools back cannot fail part way and lose them.
static_assert(noexcept(std::declval<schemacpp::ToolSet<Session>&>().release()));

TEST_CASE("a tool set keeps its tools in the order it was given them") {
  auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^room_tools>(),
                                        schemacpp::bind(std::make_shared<Counter>()));

  REQUIRE(set);
  CHECK(names_of(*set) == std::vector<std::string>{"look", "walk", "eat", "bump"});
  CHECK(set->tools()[3].description == "Add to the counter");
}

TEST_CASE("a tool set finds a tool by its exact name") {
  const auto set = room_set();

  const auto* eat = set.find("eat");
  REQUIRE(eat != nullptr);
  CHECK(eat->name == "eat");
  CHECK(eat->description == "Eat something");
  CHECK(eat == &set.tools()[2]);
  CHECK(set.find("look") == &set.tools()[0]);
  CHECK(set.find("fly") == nullptr);
  CHECK(set.find("ea") == nullptr);
  CHECK(set.find("eats") == nullptr);
  CHECK(set.find("") == nullptr);

  const schemacpp::ToolSet<> empty{};
  CHECK(empty.tools().empty());
  CHECK(empty.find("eat") == nullptr);
}

TEST_CASE("a tool set calls the named tool and returns what it returns") {
  auto set = room_set();

  const auto walked = set.invoke("walk", json(R"({"steps":3})"));
  REQUIRE(walked);
  CHECK(walked->text == "3");

  const auto looked = set.invoke("look", json("{}"));
  REQUIRE(looked);
  CHECK(looked->text == R"("a quiet room")");

  // The tool's own failures pass through unchanged: a refusal and a decode.
  const auto refused = set.invoke("eat", json(R"({"food":"soup"})"));
  REQUIRE_FALSE(refused);
  CHECK(refused.error().model_message == "not hungry");
  CHECK(refused.error().message == "refused soup");
  CHECK(refused.error().issues.empty());

  const auto undecoded = set.invoke("walk", json("{}"));
  REQUIRE_FALSE(undecoded);
  CHECK(undecoded.error().model_message == "$.steps is a required member");
  CHECK(undecoded.error().message == "$.steps is a required member");
  CHECK(undecoded.error().issues == std::vector<schemacpp::Issue>{{
                                        .kind = schemacpp::IssueKind::missing_member,
                                        .path = {std::string{"steps"}},
                                        .reason = "is a required member",
                                    }});
}

TEST_CASE("a tool set tells the model which tools there are") {
  auto set = room_set();

  // Set order, not name order.
  const auto unknown = set.invoke("fly", json("{}"));
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message ==
        R"(unknown tool "fly"; known tools: look, walk, eat)");
  CHECK(unknown.error().message == unknown.error().model_message);
  CHECK(unknown.error().issues.empty());

  // A host without a set gets the same answer, in the order it gives the names.
  constexpr std::array<std::string_view, 3> names{"look", "walk", "eat"};
  const auto built = schemacpp::unknown_tool_error("fly", names);
  CHECK(built.model_message == unknown.error().model_message);
  CHECK(built.message == unknown.error().message);
  CHECK(built.issues.empty());

  // The requested name is the model's own text, so it is escaped as one string.
  const auto escaped = set.invoke("say \"hi\"\n\x01", json("{}"));
  REQUIRE_FALSE(escaped);
  CHECK(escaped.error().model_message ==
        R"(unknown tool "say \"hi\"\n\u0001"; known tools: look, walk, eat)");

  schemacpp::ToolSet<> empty{};
  const auto none = empty.invoke("fly", json("{}"));
  REQUIRE_FALSE(none);
  CHECK(none.error().model_message == R"(unknown tool "fly"; there are no tools)");
  CHECK(schemacpp::unknown_tool_error("fly", {}).model_message ==
        none.error().model_message);

  auto made_empty = schemacpp::ToolSet<>::make({});
  REQUIRE(made_empty);
  CHECK(made_empty->invoke("", json("{}")).error().model_message ==
        R"(unknown tool ""; there are no tools)");
}

TEST_CASE("a tool set refuses two tools of one name") {
  const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^room_tools>(),
                                              schemacpp::bind<^^room_tools>());

  REQUIRE_FALSE(set);
  CHECK(set.error().message == R"(two tools are named "eat")");
  CHECK(set.error().model_message.empty());
  CHECK(set.error().issues.empty());
}

TEST_CASE("a tool set refuses a tool that has no handler") {
  // Calling an empty handler is undefined behavior, so the fault is reported
  // when the set is made, not when a model first calls the tool.
  std::vector<schemacpp::BoundTool<>> tools{};
  tools.push_back(named("look"));
  tools.push_back(schemacpp::BoundTool<>{.name = "ghost"});
  const auto set = schemacpp::ToolSet<>::make(std::move(tools));

  REQUIRE_FALSE(set);
  CHECK(set.error().message == R"(tool "ghost" has no handler)");
  CHECK(set.error().model_message.empty());
  CHECK(set.error().issues.empty());
}

TEST_CASE("a tool set spells a known name that is not one plain word as a string") {
  constexpr std::array<std::string_view, 6> names{"get-weather",         "fs.read_file",
                                                  "list, delete",        "say \"hi\"",
                                                  "m\xC3\xA9t\xC3\xA9o", ""};
  std::vector<schemacpp::BoundTool<>> tools{};
  for (const auto name : names) {
    tools.push_back(named(std::string{name}));
  }
  auto set = schemacpp::ToolSet<>::make(std::move(tools));
  REQUIRE(set);

  const auto unknown = set->invoke("fly", json("{}"));
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message ==
        "unknown tool \"fly\"; known tools: get-weather, fs.read_file, "
        "\"list, delete\", \"say \\\"hi\\\"\", \"m\xC3\xA9t\xC3\xA9o\", \"\"");
  CHECK(schemacpp::unknown_tool_error("fly", names).model_message ==
        unknown.error().model_message);

  // A quoted name is still looked up as the tool's own.
  const auto called = set->invoke("list, delete", json("{}"));
  REQUIRE(called);
  CHECK(called->text == R"("list, delete")");
}

TEST_CASE("a tool set gives its tools back to be changed") {
  auto set = room_set();

  auto tools = set.release();
  CHECK(set.tools().empty());
  CHECK(set.find("eat") == nullptr);
  CHECK(set.invoke("eat", json("{}")).error().model_message ==
        R"(unknown tool "eat"; there are no tools)");
  REQUIRE(tools.size() == 3);
  CHECK(tools[0].name == "look");

  std::erase_if(tools, [](const auto& tool) { return tool.name == "eat"; });
  tools.push_back(named("sleep"));
  auto changed = schemacpp::ToolSet<>::make(std::move(tools));
  REQUIRE(changed);
  CHECK(names_of(*changed) == std::vector<std::string>{"look", "walk", "sleep"});
  CHECK(changed->find("eat") == nullptr);
  const auto slept = changed->invoke("sleep", json("{}"));
  REQUIRE(slept);
  CHECK(slept->text == R"("sleep")");
  const auto walked = changed->invoke("walk", json(R"({"steps":2})"));
  REQUIRE(walked);
  CHECK(walked->text == "2");
}

TEST_CASE("a tool set passes its call context through") {
  auto set =
      schemacpp::ToolSet<Session>::make(schemacpp::bind<^^guest_tools, Session>());
  REQUIRE(set);
  const Session session{.user = "ada"};

  const auto greeted = set->invoke("greet", session, json(R"({"greeting":"hello"})"));
  REQUIRE(greeted);
  CHECK(greeted->text == R"("hello, ada")");

  const auto unknown = set->invoke("wave", session, json("{}"));
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message == R"(unknown tool "wave"; known tools: greet)");
}

TEST_CASE("a const tool set calls known tools and answers unknown names") {
  const auto set = room_set();

  const auto walked = set.invoke("walk", json(R"({"steps":4})"));
  REQUIRE(walked);
  CHECK(walked->text == "4");
  const auto unknown = set.invoke("fly", json("{}"));
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message ==
        R"(unknown tool "fly"; known tools: look, walk, eat)");

  // A tool found in a const set can be called without going back to the set.
  const auto* look = set.find("look");
  REQUIRE(look != nullptr);
  const auto looked = look->invoke(json("{}"));
  REQUIRE(looked);
  CHECK(looked->text == R"("a quiet room")");

  const auto made =
      schemacpp::ToolSet<Session>::make(schemacpp::bind<^^guest_tools, Session>());
  REQUIRE(made);
  const schemacpp::ToolSet<Session>& guests = *made;
  const Session session{.user = "bo"};
  const auto greeted = guests.invoke("greet", session, json(R"({"greeting":"hi"})"));
  REQUIRE(greeted);
  CHECK(greeted->text == R"("hi, bo")");
  const auto waved = guests.invoke("wave", session, json("{}"));
  REQUIRE_FALSE(waved);
  CHECK(waved.error().model_message == R"(unknown tool "wave"; known tools: greet)");
}

TEST_CASE("a tool set calls a toolbox's tools on the one object") {
  auto counter = std::make_shared<Counter>();
  auto set = schemacpp::ToolSet<>::make(schemacpp::bind(counter));
  REQUIRE(set);

  const auto first = set->invoke("bump", json(R"({"by":2})"));
  const auto second = set->invoke("bump", json(R"({"by":3})"));
  REQUIRE(first);
  REQUIRE(second);
  CHECK(first->text == "2");
  CHECK(second->text == "5");
  CHECK(counter->total() == 5);
}

TEST_CASE("a moved tool set keeps its index") {
  auto source = room_set();
  auto moved = std::move(source);

  REQUIRE(moved.find("eat") != nullptr);
  CHECK(moved.find("eat")->description == "Eat something");
  const auto stepped = moved.invoke("walk", json(R"({"steps":1})"));
  REQUIRE(stepped);
  CHECK(stepped->text == "1");

  schemacpp::ToolSet<> assigned{};
  assigned = std::move(moved);
  CHECK(names_of(assigned) == std::vector<std::string>{"look", "walk", "eat"});
  const auto looked = assigned.invoke("look", json("{}"));
  REQUIRE(looked);
  CHECK(looked->text == R"("a quiet room")");
}

TEST_CASE("several threads call one const tool set at once") {
  // A handler that counts its calls keeps the count outside itself, in an atomic
  // it shares, as a const-callable handler must.
  auto calls = std::make_shared<std::atomic<std::int64_t>>(0);
  auto tools = schemacpp::bind<^^room_tools>();
  tools.push_back(
      schemacpp::make_tool<NoArguments>("count", "Count calls", [calls](NoArguments) {
        return calls->fetch_add(1) + 1;
      }));
  CHECK(tools.back().input_schema.text == schemacpp::input_schema_v<NoArguments>);
  REQUIRE(tools.back().output_schema);
  CHECK(tools.back().output_schema->text == schemacpp::schema_v<std::int64_t>);
  auto made = schemacpp::ToolSet<>::make(std::move(tools));
  REQUIRE(made);
  const schemacpp::ToolSet<>& set = *made;

  constexpr std::size_t threads = 4;
  constexpr std::int64_t rounds = 200;
  // Catch2's assertions are not thread-safe, so each thread only tallies what it
  // saw, and the main thread checks the tallies once every thread has finished.
  std::array<std::int64_t, threads> wrong{};
  std::array<std::int64_t, threads> highest{};
  {
    std::vector<std::jthread> workers{};
    for (std::size_t worker = 0; worker < threads; ++worker) {
      workers.emplace_back([&set, &wrong, &highest, worker] {
        for (std::int64_t round = 0; round < rounds; ++round) {
          const auto steps = std::to_string(round);
          const auto walked = set.invoke("walk", json(R"({"steps":)" + steps + "}"));
          if (!walked || walked->text != steps) {
            ++wrong[worker];
          }
          const auto counted = set.invoke("count", json("{}"));
          if (!counted) {
            ++wrong[worker];
            continue;
          }
          highest[worker] = std::max(
              highest[worker], static_cast<std::int64_t>(std::stoll(counted->text)));
        }
      });
    }
  }

  CHECK(wrong == std::array<std::int64_t, threads>{});
  // Every call was counted once, and the last one saw the whole count.
  CHECK(calls->load() == static_cast<std::int64_t>(threads) * rounds);
  CHECK(std::ranges::max(highest) == calls->load());
}

TEST_CASE("a set checks single tools and groups together in listing order") {
  const auto set = schemacpp::ToolSet<>::make(
      named("start"), schemacpp::bind<^^room_tools>(),
      schemacpp::make_tool<NoArguments>("finish", "Finish",
                                        [](NoArguments) { return 1; }));
  REQUIRE(set);
  CHECK(names_of(*set) ==
        std::vector<std::string>{"start", "look", "walk", "eat", "finish"});
  const auto answer = set->invoke("finish", "{}");
  REQUIRE(answer);
  CHECK(answer->text == "1");
  const auto one = schemacpp::ToolSet<>::make(named("one"));
  REQUIRE(one);
  CHECK(one->find("one") != nullptr);
  const auto duplicate =
      schemacpp::ToolSet<>::make(schemacpp::bind<^^room_tools>(), named("walk"));
  REQUIRE_FALSE(duplicate);
  CHECK(duplicate.error().message == R"(two tools are named "walk")");
  const auto missing =
      schemacpp::ToolSet<>::make(named("ok"), schemacpp::BoundTool<>{.name = "none"});
  REQUIRE_FALSE(missing);
  CHECK(missing.error().message == R"(tool "none" has no handler)");
  const auto contextual = schemacpp::ToolSet<Session>::make(
      {},
      schemacpp::make_tool<NoArguments, Session>(
          "id", "Current ID",
          [](const Session& session, NoArguments) { return session.user; }),
      schemacpp::bind<^^guest_tools, Session>());
  REQUIRE(contextual);
  CHECK(names_of(*contextual) == std::vector<std::string>{"id", "greet"});
}

namespace catalog_metadata {
[[
  = schemacpp::tool{"Count something"}, = schemacpp::title{"Old counter"},
  = schemacpp::deprecated
]] inline int count(int n) {
  return n;
}
[[= schemacpp::tool{"Read something"}]] inline void read() {}
} // namespace catalog_metadata

TEST_CASE("tool catalog metadata travels with the binding and its descriptor") {
  constexpr auto catalog = schemacpp::describe<^^catalog_metadata>();
  static_assert(catalog[0].title == "Old counter" && catalog[0].deprecated);
  static_assert(catalog[1].title.empty() && !catalog[1].deprecated);
  const auto tools = schemacpp::bind<^^catalog_metadata>();
  REQUIRE(tools.size() == catalog.size());
  for (std::size_t i = 0; i < catalog.size(); ++i) {
    CHECK(tools[i].title == catalog[i].title);
    CHECK(tools[i].deprecated == catalog[i].deprecated);
    CHECK(tools[i].input_schema.text == catalog[i].input_schema);
    CHECK_FALSE(tools[i].input_schema.text.contains("Old counter"));
  }
  CHECK(tools[0].name == "count");
  CHECK(tools[0].description == "Count something");
}

TEST_CASE("tool set reports size, emptiness, containment, and scales cleanly") {
  schemacpp::ToolSet<> empty{};
  CHECK(empty.empty());
  CHECK(empty.size() == 0);
  CHECK_FALSE(empty.contains("anything"));

  std::vector<schemacpp::BoundTool<>> many{};
  many.reserve(64);
  for (int i = 0; i < 64; ++i) {
    many.push_back(named("tool_" + std::to_string(i)));
  }
  auto made = schemacpp::ToolSet<>::make(std::move(many));
  REQUIRE(made);
  CHECK_FALSE(made->empty());
  CHECK(made->size() == 64);
  for (int i = 0; i < 64; ++i) {
    const auto tool_name = "tool_" + std::to_string(i);
    CHECK(made->contains(tool_name));
    const auto* found = made->find(tool_name);
    REQUIRE(found != nullptr);
    CHECK(found->name == tool_name);
  }
  CHECK_FALSE(made->contains("tool_64"));
  CHECK(made->find("tool_64") == nullptr);
  const auto unknown64 = made->invoke("tool_64", "{}");
  REQUIRE_FALSE(unknown64);
  CHECK(unknown64.error().model_message.starts_with(
      R"(unknown tool "tool_64"; known tools: tool_0, )"));

  const auto released = made->release();
  CHECK(released.size() == 64);
  CHECK(made->empty());
  CHECK(made->size() == 0);
  CHECK_FALSE(made->contains("tool_0"));

  // Exercise the >64 fallback path in unknown_tool.
  std::vector<schemacpp::BoundTool<>> large{};
  large.reserve(70);
  for (int i = 0; i < 70; ++i) {
    large.push_back(named("t" + std::to_string(i)));
  }
  const auto big = schemacpp::ToolSet<>::make(std::move(large));
  REQUIRE(big);
  const auto unknown70 = big->invoke("missing", "{}");
  REQUIRE_FALSE(unknown70);
  CHECK(unknown70.error().model_message.ends_with(", t69"));
}
