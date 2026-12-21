// Calling a tool with arguments the host has already parsed: a view of part of
// a larger document goes to the handler as it is, and answers what the text of
// those arguments answers, without being written out and parsed again.

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// A host's call context. schemacpp only passes it through.
struct Session {
  std::string user{};
};

struct Point {
  std::int32_t x;
  std::int32_t y;
};

} // namespace

namespace trail_tools {

[[= schemacpp::tool{"Walk some steps"}]] inline std::int32_t walk(std::int32_t steps) {
  return steps * 2;
}

[[= schemacpp::tool{"Mark a point"}]] inline std::string mark(std::string label,
                                                              std::vector<Point> at) {
  return label + ":" + std::to_string(at.size());
}

[[= schemacpp::tool{"Rest for a while"}]] inline schemacpp::Status
    rest(std::int32_t minutes) {
  if (minutes > 60) {
    return std::unexpected(schemacpp::tool_error("that is too long", "rest refused"));
  }
  return {};
}

} // namespace trail_tools

namespace hut_tools {

[[= schemacpp::tool{"Sign the hut's book"}]] inline std::string
    sign(const Session& session, std::string note) {
  return session.user + ": " + note;
}

} // namespace hut_tools

namespace {

class Tally {
public:
  [[= schemacpp::tool{"Add to the tally"}]] std::int64_t add(std::int64_t by) {
    total_ += by;
    return total_;
  }

private:
  std::int64_t total_{};
};

using schemacpp::Json;
using schemacpp::JsonView;
using schemacpp::Result;

[[nodiscard]] Json json(std::string text) { return Json{.text = std::move(text)}; }

// What a host holds after it has parsed a whole request once: the view of the
// request's `arguments` member. The view shares the document, so it outlives
// the request's root.
[[nodiscard]] JsonView arguments_of(const std::string_view request) {
  const auto parsed = JsonView::parse(request);
  REQUIRE(parsed);
  const auto call = parsed->find("call");
  REQUIRE(call);
  const auto arguments = call->find("arguments");
  REQUIRE(arguments);
  return *arguments;
}

// A request that calls a tool with `arguments`, spelled as a sender might.
[[nodiscard]] std::string request_with(const std::string_view arguments) {
  return R"({ "id": 7, "call": { "name": "tool", "arguments": )" +
         std::string{arguments} + R"( }, "trace": [1, 2] })";
}

// Whether two calls answered alike: the same result, or the same failure.
[[nodiscard]] bool same_answer(const Result<Json>& left, const Result<Json>& right) {
  if (left.has_value() != right.has_value()) {
    return false;
  }
  if (left) {
    return left->text == right->text;
  }
  return left.error().message == right.error().message &&
         left.error().model_message == right.error().model_message &&
         left.error().location == right.error().location &&
         left.error().json_error == right.error().json_error &&
         left.error().issues == right.error().issues;
}

// The tool of `tools` named `name`.
template <typename Context>
[[nodiscard]] const schemacpp::BoundTool<Context>&
named(const std::vector<schemacpp::BoundTool<Context>>& tools,
      const std::string_view name) {
  for (const auto& tool : tools) {
    if (tool.name == name) {
      return tool;
    }
  }
  FAIL("no tool is named " << name);
  return tools.front();
}

// ---- The two forms of a call --------------------------------------------------

// A handler is called through a const ToolFunction with a view as it is with
// text, preceded by the context when it has one, and answers a Result<Json>.
static_assert(std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<>&,
                                    const JsonView&>);
static_assert(
    std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<>&, Json>);
static_assert(
    std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<Session>&,
                          const Session&, const JsonView&>);
static_assert(
    std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<Session>&,
                          const Session&, Json>);
static_assert(
    !std::is_invocable_v<const schemacpp::ToolFunction<Session>&, const JsonView&>);
static_assert(!std::is_invocable_v<const schemacpp::ToolFunction<>&, const Session&,
                                   const JsonView&>);

// A handler stays move-only, and is made from a callable of either form.
static_assert(std::is_nothrow_move_constructible_v<schemacpp::ToolFunction<>>);
static_assert(sizeof(schemacpp::ToolFunction<>) <
              2 * sizeof(std::move_only_function<Result<Json>(Json) const>));
static_assert(std::is_nothrow_move_assignable_v<schemacpp::ToolFunction<>>);
static_assert(!std::is_copy_constructible_v<schemacpp::ToolFunction<>>);
static_assert(!std::is_copy_assignable_v<schemacpp::ToolFunction<Session>>);
static_assert(std::is_convertible_v<Result<Json> (*)(const JsonView&),
                                    schemacpp::ToolFunction<>>);
static_assert(std::is_convertible_v<Result<Json> (*)(Json), schemacpp::ToolFunction<>>);
static_assert(
    std::is_convertible_v<Result<Json> (*)(const Json&), schemacpp::ToolFunction<>>);
static_assert(std::is_convertible_v<Result<Json> (*)(const Session&, const JsonView&),
                                    schemacpp::ToolFunction<Session>>);
static_assert(std::is_convertible_v<Result<Json> (*)(const Session&, Json),
                                    schemacpp::ToolFunction<Session>>);
// Not from a callable of the other context's form, nor from one that takes
// neither text nor a view.
static_assert(!std::is_convertible_v<Result<Json> (*)(const JsonView&),
                                     schemacpp::ToolFunction<Session>>);
static_assert(!std::is_convertible_v<Result<Json> (*)(const Session&, Json),
                                     schemacpp::ToolFunction<>>);
static_assert(
    !std::is_convertible_v<Result<Json> (*)(std::string), schemacpp::ToolFunction<>>);

TEST_CASE("a tool called with a parsed sub-view answers as the text call does") {
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& mark = named(tools, "mark");
  const std::string_view arguments =
      R"({ "label": "cairn", "at": [ {"x": 1, "y": 2}, {"y": 4, "x": 3} ] })";

  // Parsed once, as part of the request that carries it.
  const JsonView view = arguments_of(request_with(arguments));
  const auto from_view = mark.invoke(view);
  REQUIRE(from_view);
  CHECK(from_view->text == R"("cairn:2")");
  CHECK(same_answer(from_view, mark.invoke(json(std::string{arguments}))));

  // The view is only read, so it can be passed again, and to another tool.
  CHECK(same_answer(mark.invoke(view), from_view));
  const auto elsewhere = named(tools, "walk").invoke(view);
  REQUIRE_FALSE(elsewhere);
  CHECK(same_answer(elsewhere,
                    named(tools, "walk").invoke(json(std::string{arguments}))));
}

TEST_CASE("a view call fails as the text call does") {
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& mark = named(tools, "mark");
  const auto& rest = named(tools, "rest");

  SECTION("arguments that do not decode") {
    const std::string_view arguments =
        R"({"label":7,"at":[{"x":1,"y":2},{"x":"east"}],"color":"red"})";
    const auto from_view = mark.invoke(arguments_of(request_with(arguments)));
    REQUIRE_FALSE(from_view);
    CHECK(from_view.error().issues.size() == 4);
    CHECK(from_view.error().model_message == "$ contains unknown member \"color\"\n"
                                             "$.label must be a string\n"
                                             "$.at[1].x must be an integer\n"
                                             "$.at[1].y is a required member");
    CHECK(same_answer(from_view, mark.invoke(json(std::string{arguments}))));
  }

  SECTION("a tool that refuses") {
    const auto from_view = rest.invoke(arguments_of(request_with(R"({"minutes":90})")));
    REQUIRE_FALSE(from_view);
    CHECK(from_view.error().model_message == "that is too long");
    CHECK(from_view.error().message == "rest refused");
    CHECK(same_answer(from_view, rest.invoke(json(R"({"minutes":90})"))));
  }

  SECTION("a tool that acknowledges") {
    const auto from_view = rest.invoke(arguments_of(request_with(R"({"minutes":5})")));
    REQUIRE(from_view);
    CHECK(from_view->text == "{}");
  }
}

TEST_CASE("a view that is not an object fails through the argument object's decode") {
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& walk = named(tools, "walk");

  for (const std::string_view arguments :
       {"[3]", R"("steps")", "3", "true", "null", R"([{"steps":3}])"}) {
    CAPTURE(arguments);
    const auto from_view = walk.invoke(arguments_of(request_with(arguments)));
    REQUIRE_FALSE(from_view);
    REQUIRE(from_view.error().issues.size() == 1);
    CHECK(from_view.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
    CHECK(from_view.error().issues[0].path.empty());
    CHECK(from_view.error().model_message == "$ must be an object");
    CHECK(same_answer(from_view, walk.invoke(json(std::string{arguments}))));
  }

  // A default-constructed view shows a null.
  const auto from_empty = walk.invoke(JsonView{});
  REQUIRE_FALSE(from_empty);
  CHECK(same_answer(from_empty, walk.invoke(json("null"))));
}

TEST_CASE("text that is not JSON is the text call's failure alone") {
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& walk = named(tools, "walk");

  const auto from_text = walk.invoke(json(R"({"steps" 3})"));
  REQUIRE_FALSE(from_text);
  CHECK(from_text.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(from_text.error().location == schemacpp::JsonLocation{9, 1, 10});
  CHECK(from_text.error().json_error == schemacpp::JsonErrorKind::invalid_syntax);
  CHECK(from_text.error().message ==
        "tool arguments are not valid JSON: expected ':' at line 1, column 10");
  CHECK(from_text.error().model_message == from_text.error().message);
  REQUIRE(from_text.error().issues.size() == 1);
  CHECK(from_text.error().issues[0].kind == schemacpp::IssueKind::invalid_json);

  // The same characters inside a request the host parsed are a string, which a
  // view shows as one: it is the wrong type, not text that failed to parse.
  const auto from_view = walk.invoke(arguments_of(request_with(R"("{\"steps\" 3}")")));
  REQUIRE_FALSE(from_view);
  CHECK_FALSE(from_view.error().location);
  CHECK_FALSE(from_view.error().json_error);
  CHECK(from_view.error().model_message == "$ must be an object");
}

TEST_CASE("JSON input positions agree across parse, decode and bound tools") {
  using enum schemacpp::JsonErrorKind;
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& walk = named(tools, "walk");
  struct Example {
    std::string_view text;
    schemacpp::JsonLocation expected;
    schemacpp::JsonErrorKind kind;
  };
  const std::string too_deep(schemacpp::max_json_depth + 1U, '[');
  for (const auto& [text, expected, kind] : std::vector<Example>{
           {"", {0, 1, 1}, empty_input},
           {"[1,\n", {4, 2, 1}, unexpected_end_of_input},
           {"true false", {5, 1, 6}, trailing_text},
           {"[\n  \"é😀\" x]", {13, 2, 8}, invalid_syntax},
           {R"(["\u00e9" x])", {10, 1, 11}, invalid_syntax},
           {"1e400", {0, 1, 1}, number_out_of_range},
           {R"(["open)", {1, 1, 2}, unterminated_string},
           {"\"a\nb\"", {2, 1, 3}, control_character},
           {R"("x\q")", {2, 1, 3}, invalid_escape},
           {"\"\xFF\"", {1, 1, 2}, invalid_utf8},
           {too_deep,
            {schemacpp::max_json_depth, 1, schemacpp::max_json_depth + 1U},
            nesting_too_deep}}) {
    CAPTURE(text);
    const auto parsed = JsonView::parse(text);
    REQUIRE_FALSE(parsed);
    CHECK(parsed.error().location == expected);
    CHECK(parsed.error().json_error == kind);
    CHECK(parsed.error().message.ends_with(" at line " + std::to_string(expected.line) +
                                           ", column " +
                                           std::to_string(expected.column)));
    CHECK(parsed.error().issues.empty());
    const auto invoked = walk.invoke(text);
    REQUIRE_FALSE(invoked);
    CHECK(invoked.error().stage == schemacpp::ErrorStage::arguments);
    for (const auto& result :
         {schemacpp::decode<Point>(text).error(),
          schemacpp::decode<Point>(json(std::string{text})).error(), invoked.error()}) {
      CHECK(result.location == expected);
      CHECK(result.json_error == kind);
      REQUIRE(result.issues.size() == 1);
      CHECK(result.issues.front().kind == schemacpp::IssueKind::invalid_json);
      CHECK(result.issues.front().path.empty());
    }
  }
  struct Positive {
    [[= schemacpp::range{.min = 1}]] int count;
  };
  CHECK_FALSE(schemacpp::validate(Positive{0}).error().location);
  CHECK_FALSE(schemacpp::validate(Positive{0}).error().json_error);
  CHECK_FALSE(schemacpp::decode<Positive>(R"({"count":0})").error().location);
  CHECK_FALSE(schemacpp::decode<Positive>(R"({"count":0})").error().json_error);
  CHECK_FALSE(schemacpp::encode(json("{")).error().location);
  CHECK_FALSE(schemacpp::encode(json("{")).error().json_error);
  CHECK_FALSE(
      schemacpp::decode<Point>(R"("{")", {.coerce_structures = true}).error().location);
  CHECK_FALSE(schemacpp::decode<Point>(R"("{")", {.coerce_structures = true})
                  .error()
                  .json_error);
}

TEST_CASE("typed inputs can reject duplicates in text, views and subtrees") {
  constexpr schemacpp::DecodeOptions unique{.coerce_structures = true,
                                            .reject_duplicate_keys = true};
  int calls = 0;
  const auto tool = schemacpp::make_tool<Point>(
      "mark", "Mark a point",
      [&](Point point) {
        ++calls;
        return point.x;
      },
      unique);
  const auto raw = json("  "
                        R"({"x":1,"y":3,"\u0078":2})");
  const auto view = JsonView::parse(raw).value();
  CHECK(schemacpp::decode<Point>(view)->x == 2);
  for (const auto& err :
       {schemacpp::decode<Point>(raw.text, unique).error(),
        schemacpp::decode<Point>(raw, unique).error(),
        schemacpp::decode<Json>(view, unique).error(), tool.invoke(raw.text).error(),
        tool.invoke(raw).error(), tool.invoke(view).error()}) {
    CHECK(err.location == schemacpp::JsonLocation{15, 1, 16});
    CHECK(err.json_error == schemacpp::JsonErrorKind::duplicate_key);
    REQUIRE(err.issues.size() == 1);
    CHECK(err.issues.front().kind == schemacpp::IssueKind::invalid_json);
    CHECK(err.issues.front().path.empty());
    CHECK(err.model_message.contains(R"(duplicate key "x")"));
  }
  CHECK(tool.invoke(raw.text).error().stage == schemacpp::ErrorStage::arguments);
  CHECK(tool.invoke(view).error().stage == schemacpp::ErrorStage::arguments);

  // Syntax errors take precedence over duplicates across parse, decode and tools.
  const std::string_view broken_dup = R"({"x":1,"\u0078":2,})";
  CHECK(
      JsonView::parse(broken_dup, {.reject_duplicate_keys = true}).error().json_error ==
      schemacpp::JsonErrorKind::invalid_syntax);
  CHECK(schemacpp::decode<Point>(broken_dup, unique).error().json_error ==
        schemacpp::JsonErrorKind::invalid_syntax);
  const auto broken_call = tool.invoke(broken_dup);
  REQUIRE_FALSE(broken_call);
  CHECK(broken_call.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(broken_call.error().json_error == schemacpp::JsonErrorKind::invalid_syntax);

  const auto coerced = tool.invoke(schemacpp::escape_json_string(raw.text));
  REQUIRE_FALSE(coerced);
  CHECK(coerced.error().stage == schemacpp::ErrorStage::arguments);
  CHECK_FALSE(coerced.error().location);
  CHECK_FALSE(coerced.error().json_error);
  CHECK(calls == 0);

  const auto tally = std::make_shared<Tally>();
  const auto tools = schemacpp::bind(tally, {.reject_duplicate_keys = true});
  const auto& add = named(tools, "add");
  const auto rejected = add.invoke(arguments_of(request_with(R"({"by":5,"by":7})")));
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(rejected.error().json_error == schemacpp::JsonErrorKind::duplicate_key);
  CHECK(rejected.error().location->offset ==
        request_with(R"({"by":5,"by":7})").rfind(R"("by")"));
  CHECK_FALSE(add.invoke(R"({"by":5,"by":7})"));
  CHECK(add.invoke(
               arguments_of(R"({"other":{"x":1,"x":2},"call":{"arguments":{"by":3}}})"))
            ->text == "3");
}

TEST_CASE("an issue limit cannot recover a rejected duplicate in a coerced object") {
  struct Row {
    [[= schemacpp::default_on_error]] Point point{};
  };
  struct Input {
    [[= schemacpp::default_on_error]] std::vector<Row> rows{};
  };
  struct Direct {
    [[= schemacpp::default_on_error]] std::vector<Point> rows{};
  };
  constexpr schemacpp::DecodeOptions unique{.coerce_structures = true,
                                            .reject_duplicate_keys = true};
  int calls = 0;
  const auto tool = schemacpp::make_tool<Input>(
      "read", "Read points", [&](Input) { return ++calls; }, unique);
  std::string prefix = "[";
  for (std::size_t i = 0; i < schemacpp::max_issues; ++i) {
    prefix += "null,";
  }
  const auto point = schemacpp::escape_json_string(R"({"x":0,"x":1,"y":2})");
  const auto input = R"({"rows":)" + prefix + R"({"point":)" + point + "}]}";
  const auto view = JsonView::parse(input).value();
  for (const auto& err :
       {schemacpp::decode<Input>(input, unique).error(), tool.invoke(view).error()}) {
    REQUIRE(err.issues.size() == 1);
    CHECK(err.issues.front().kind == schemacpp::IssueKind::invalid_json);
    CHECK(schemacpp::json_path(err.issues.front().path) == "$.rows[64].point");
  }
  CHECK(calls == 0);
  const auto direct = prefix + point + "]";
  CHECK(schemacpp::decode<Direct>(R"({"rows":)" + direct + "}", unique)
            .error()
            .issues.front()
            .kind == schemacpp::IssueKind::invalid_json);
  const auto capped = schemacpp::decode<std::vector<Point>>(direct, unique);
  REQUIRE_FALSE(capped);
  CHECK(capped.error().issues.size() == schemacpp::max_issues);
  CHECK(capped.error().truncated);
  CHECK(schemacpp::decode<Input>(R"({"rows":)" + prefix + "null]}", unique));
}

// The host's parser read `1e2` as a number with an exponent, which is not an
// integer, and the decoder reads that very node. Written out, the number is
// spelled `100`, which a second parse would read as an integer: the path a host
// had to take before a handler read a view.
TEST_CASE("a view call decodes the document the host parsed, not a copy of it") {
  const auto tools = schemacpp::bind<^^trail_tools>();
  const auto& walk = named(tools, "walk");
  const std::string_view arguments = R"({"steps":1e2})";
  const JsonView view = arguments_of(request_with(arguments));

  const auto from_view = walk.invoke(view);
  REQUIRE_FALSE(from_view);
  CHECK(from_view.error().model_message == "$.steps must be an integer");
  CHECK(same_answer(from_view, walk.invoke(json(std::string{arguments}))));

  const Json rewritten = view.to_json();
  CHECK(rewritten.text == R"({"steps":100})");
  const auto reparsed = walk.invoke(rewritten);
  REQUIRE(reparsed);
  CHECK(reparsed->text == "200");
}

// A view is an overload beside text, so a call that spells a Json in braces
// still names the text.
TEST_CASE("arguments spelled in braces are text") {
  const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^trail_tools>());
  REQUIRE(set);
  const auto* walk = set->find("walk");
  REQUIRE(walk != nullptr);
  const auto direct = walk->invoke({.text = R"({"steps":1})"});
  REQUIRE(direct);
  CHECK(direct->text == "2");
  const auto by_name = set->invoke("walk", {R"({"steps":2})"});
  REQUIRE(by_name);
  CHECK(by_name->text == "4");
}

// ---- Contexts, toolboxes, and handlers -----------------------------------------

TEST_CASE("a tool with a context takes it before the view") {
  const auto tools = schemacpp::bind<^^hut_tools, Session>();
  REQUIRE(tools.size() == 1);
  const Session session{.user = "ada"};
  const std::string_view arguments = R"({"note":"fine weather"})";

  const auto from_view =
      tools[0].invoke(session, arguments_of(request_with(arguments)));
  REQUIRE(from_view);
  CHECK(from_view->text == R"("ada: fine weather")");
  CHECK(same_answer(from_view, tools[0].invoke(session, json(std::string{arguments}))));

  const auto rejected = tools[0].invoke(session, arguments_of(request_with("{}")));
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message == "$.note is a required member");
}

TEST_CASE("a toolbox member is called with a view on the one object") {
  const auto tools = schemacpp::bind(std::make_shared<Tally>());
  REQUIRE(tools.size() == 1);
  const JsonView view = arguments_of(request_with(R"({"by":5})"));

  const auto first = tools[0].invoke(view);
  REQUIRE(first);
  CHECK(first->text == "5");
  const auto second = tools[0].invoke(json(R"({"by":5})"));
  REQUIRE(second);
  CHECK(second->text == "10");
  const auto third = tools[0].invoke(view);
  REQUIRE(third);
  CHECK(third->text == "15");
}

TEST_CASE("a bind_handler() handler is called with a view or with text") {
  const auto distance = schemacpp::bind_handler<Point>(
      [](const Point point) { return point.x + point.y; });
  const auto from_view = distance(arguments_of(request_with(R"({"y":40,"x":2})")));
  REQUIRE(from_view);
  CHECK(from_view->text == "42");
  CHECK(same_answer(from_view, distance(json(R"({"y":40,"x":2})"))));

  const auto rejected = distance(arguments_of(request_with(R"({"x":2})")));
  REQUIRE_FALSE(rejected);
  CHECK(same_answer(rejected, distance(json(R"({"x":2})"))));

  const auto located = schemacpp::bind_handler<Point, Session>(
      [](const Session& session, const Point point) {
        return session.user + "@" + std::to_string(point.x);
      });
  const auto with_context =
      located(Session{.user = "cy"}, arguments_of(request_with(R"({"x":9,"y":0})")));
  REQUIRE(with_context);
  CHECK(with_context->text == R"("cy@9")");
}

// ---- Tool sets ---------------------------------------------------------------

TEST_CASE("a tool set calls the named tool with a view") {
  const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^trail_tools>());
  REQUIRE(set);
  const JsonView view = arguments_of(request_with(R"({"steps":21})"));

  const auto walked = set->invoke("walk", view);
  REQUIRE(walked);
  CHECK(walked->text == "42");
  CHECK(same_answer(walked, set->invoke("walk", json(R"({"steps":21})"))));

  const auto rejected = set->invoke("mark", view);
  REQUIRE_FALSE(rejected);
  CHECK(same_answer(rejected, set->invoke("mark", json(R"({"steps":21})"))));

  const auto unknown = set->invoke("fly", view);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message ==
        R"(unknown tool "fly"; known tools: walk, mark, rest)");
  CHECK(same_answer(unknown, set->invoke("fly", json("{}"))));
}

TEST_CASE("a tool set with a context calls the named tool with a view") {
  const auto set =
      schemacpp::ToolSet<Session>::make(schemacpp::bind<^^hut_tools, Session>());
  REQUIRE(set);
  const Session session{.user = "bo"};
  const JsonView view = arguments_of(request_with(R"({"note":"snow"})"));

  const auto signed_book = set->invoke("sign", session, view);
  REQUIRE(signed_book);
  CHECK(signed_book->text == R"("bo: snow")");
  CHECK(same_answer(signed_book,
                    set->invoke("sign", session, json(R"({"note":"snow"})"))));

  const auto unknown = set->invoke("erase", session, view);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().model_message == R"(unknown tool "erase"; known tools: sign)");
}

// ---- Handlers written by hand --------------------------------------------------

TEST_CASE("a handler written to read a view is given the view, or the parsed text") {
  // Answers the kind and size of what it was given, which for a view of part of
  // a document is that part.
  schemacpp::BoundTool<> tool{.name = "shape"};
  tool.invoke = [](const JsonView& arguments) -> Result<Json> {
    return Json{.text = std::to_string(arguments.size()) +
                        (arguments.kind() == schemacpp::JsonKind::object ? "" : "?")};
  };
  REQUIRE(tool.invoke);

  const auto from_view =
      tool.invoke(arguments_of(request_with(R"({"a":1,"b":2,"c":3})")));
  REQUIRE(from_view);
  CHECK(from_view->text == "3");
  const auto from_text = tool.invoke(json(R"({"a":1,"b":2})"));
  REQUIRE(from_text);
  CHECK(from_text->text == "2");

  // The handler parses a text call's text, so text that is not JSON never
  // reaches the callable.
  const auto invalid = tool.invoke(json("{"));
  REQUIRE_FALSE(invalid);
  CHECK(
      invalid.error().message ==
      "tool arguments are not valid JSON: unexpected end of input at line 1, column 2");

  // With a context.
  schemacpp::BoundTool<Session> greeting{
      .name = "greet",
      .invoke = [](const Session& session, const JsonView& arguments) -> Result<Json> {
        return Json{.text = schemacpp::escape_json_string(
                        session.user + std::to_string(arguments.size()))};
      },
  };
  const auto greeted = greeting.invoke(Session{.user = "di"}, json("[1,2]"));
  REQUIRE(greeted);
  CHECK(greeted->text == R"("di2")");
}

TEST_CASE("a handler written to read text is given text, as passed or as the view "
          "spells it") {
  // Answers the text it was given, as a JSON string.
  schemacpp::BoundTool<> tool{.name = "echo"};
  tool.invoke = [](const Json& arguments) -> Result<Json> {
    return Json{.text = schemacpp::escape_json_string(arguments.text)};
  };
  REQUIRE(tool.invoke);

  // Text reaches it untouched: neither parsed nor checked.
  const auto from_text = tool.invoke(json(R"({ "b": 2, "a": 1.50 })"));
  REQUIRE(from_text);
  CHECK(from_text->text == R"("{ \"b\": 2, \"a\": 1.50 }")");
  const auto unchecked = tool.invoke(json("{"));
  REQUIRE(unchecked);
  CHECK(unchecked->text == R"("{")");

  // A view reaches it as the text the view was parsed from.
  const auto from_view =
      tool.invoke(arguments_of(request_with(R"({ "b": 2, "a": 1.50 })")));
  REQUIRE(from_view);
  CHECK(from_view->text == R"("{ \"b\": 2, \"a\": 1.50 }")");

  // With a context, and through a set.
  std::vector<schemacpp::BoundTool<Session>> tools{};
  tools.push_back(schemacpp::BoundTool<Session>{
      .name = "echo",
      .invoke = [](const Session& session, Json arguments) -> Result<Json> {
        return Json{.text =
                        schemacpp::escape_json_string(session.user + arguments.text)};
      },
  });
  const auto set = schemacpp::ToolSet<Session>::make(std::move(tools));
  REQUIRE(set);
  const auto echoed = set->invoke("echo", Session{.user = "ed"},
                                  arguments_of(request_with("[ 1 , 2 ]")));
  REQUIRE(echoed);
  CHECK(echoed->text == R"("ed[ 1 , 2 ]")");
}

struct Payload {
  [[= schemacpp::default_on_error]] int id = 0;
  Json raw;
  std::string name;
};

TEST_CASE("custom views and typed payloads outlive a temporary text call") {
  JsonView retained{};
  const schemacpp::ToolFunction<> custom =
      [&](const JsonView& arguments) -> Result<Json> {
    retained = arguments.find("raw").value();
    return json("{}");
  };
  Payload stored{};
  const auto typed = schemacpp::bind_handler<Payload>(
      [&](Payload arguments) { stored = std::move(arguments); });
  constexpr std::string_view source =
      R"({"name":"one\nline","raw":{ "z":3.00, "a":1, "z":2 }})";
  REQUIRE(custom(std::string{source}));
  REQUIRE(typed(std::string{source}));
  CHECK(retained.source() == R"({ "z":3.00, "a":1, "z":2 })");
  CHECK(stored.raw.text == retained.source());
  CHECK(stored.name == "one\nline");
  CHECK(retained.to_json().text == R"({"a":1,"z":2})");
}

TEST_CASE("a recovery callback can invoke a typed tool before decoding resumes") {
  const auto tool = schemacpp::bind_handler<Payload>(
      [](Payload inner) { return inner.name + ":" + inner.raw.text; });
  bool called = false;
  const auto outer = schemacpp::decode<Payload>(
      R"({"id":"bad","name":"outer\nvalue","raw":[1.00, 2]})", {}, [&](const auto&) {
        const auto nested = tool(std::string{R"({"name":"inner","raw":[3]})"});
        REQUIRE(nested);
        CHECK(nested->text == R"("inner:[3]")");
        called = true;
      });
  REQUIRE(called);
  REQUIRE(outer);
  CHECK(outer->id == 0);
  CHECK(outer->raw.text == "[1.00, 2]");
  CHECK(outer->name == "outer\nvalue");
}

TEST_CASE("a custom handler chooses its own failure stage") {
  const schemacpp::ToolFunction<> custom = [](const JsonView&) -> Result<Json> {
    return std::unexpected(schemacpp::Error{.stage = schemacpp::ErrorStage::supplier});
  };
  CHECK(custom("{}").error().stage == schemacpp::ErrorStage::supplier);
  CHECK(custom(JsonView{}).error().stage == schemacpp::ErrorStage::supplier);
  CHECK(custom("{").error().stage == schemacpp::ErrorStage::arguments);
}

TEST_CASE("an empty handler tests as empty, and a moved one keeps its form") {
  schemacpp::ToolFunction<> empty{};
  CHECK_FALSE(empty);
  CHECK(empty == nullptr);
  const schemacpp::ToolFunction<Session> null{nullptr};
  CHECK_FALSE(null);
  Result<Json> (*missing)(const JsonView&) = nullptr;
  empty = missing;
  CHECK(empty == nullptr);

  auto tools = schemacpp::bind<^^trail_tools>();
  schemacpp::ToolFunction<> walk = std::move(tools[0].invoke);
  CHECK_FALSE(tools[0].invoke);
  REQUIRE(walk);
  CHECK(walk != nullptr);
  const auto walked = walk(arguments_of(request_with(R"({"steps":4})")));
  REQUIRE(walked);
  CHECK(walked->text == "8");

  empty = std::move(walk);
  CHECK(walk == nullptr);
  REQUIRE(empty);
  const auto again = empty(json(R"({"steps":5})"));
  REQUIRE(again);
  CHECK(again->text == "10");

  empty = nullptr;
  CHECK_FALSE(empty);
}

static_assert(std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<>&,
                                    schemacpp::JsonRef>);
static_assert(
    std::is_invocable_r_v<Result<Json>, const schemacpp::ToolFunction<Session>&,
                          const Session&, schemacpp::JsonRef>);
static_assert(
    !std::is_invocable_v<const schemacpp::ToolFunction<Session>&, schemacpp::JsonRef>);

TEST_CASE("tools and tool sets accept borrowed JsonRef arguments directly") {
  const auto doc =
      JsonView::parse(
          R"({"calls":[)"
          R"({"name":"walk","arguments":{"steps":12}},)"
          R"({"name":"mark","arguments":{"label":"ridge","at":[{"x":1,"y":2}]}},)"
          R"({"name":"sign","arguments":{"note":"warm tea"}})"
          R"(]})")
          .value();
  const auto calls = doc.find("calls").value();
  const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^trail_tools>()).value();
  const auto ctx_set =
      schemacpp::ToolSet<Session>::make(schemacpp::bind<^^hut_tools, Session>())
          .value();

  std::vector<std::string> results{};
  for (const schemacpp::JsonRef call : calls.elements()) {
    const auto name = call.find("name")->string().value();
    const schemacpp::JsonRef args = call.find("arguments").value();
    if (name == "sign") {
      const auto res = ctx_set.invoke(name, Session{.user = "ada"}, args);
      REQUIRE(res);
      results.push_back(res->text);
    } else {
      const auto res = set.invoke(name, args);
      REQUIRE(res);
      results.push_back(res->text);
    }
  }
  CHECK(results ==
        std::vector<std::string>{"24", R"("ridge:1")", R"("ada: warm tea")"});

  // Custom view handler invoked with JsonRef receives an owning JsonView it can retain.
  JsonView retained{};
  const schemacpp::ToolFunction<> custom_view =
      [&](const JsonView& args) -> Result<Json> {
    retained = args;
    return Json{.text = std::to_string(args.size())};
  };
  {
    const auto temp = JsonView::parse(R"([{"a":1,"b":2}])").value();
    const auto elems = temp.elements();
    const auto res = custom_view(*elems.begin());
    REQUIRE(res);
    CHECK(res->text == "2");
  }
  CHECK(retained.find("b")->integer() == 2);

  // Custom text handler invoked with JsonRef receives its source slice.
  const schemacpp::ToolFunction<> custom_text = [](Json args) -> Result<Json> {
    return Json{.text = schemacpp::escape_json_string(args.text)};
  };
  const auto spaced = JsonView::parse(R"([ { "k" : 1 } ])").value();
  const auto spaced_elems = spaced.elements();
  const auto text_res = custom_text(*spaced_elems.begin());
  REQUIRE(text_res);
  CHECK(text_res->text == R"("{ \"k\" : 1 }")");
}

} // namespace
