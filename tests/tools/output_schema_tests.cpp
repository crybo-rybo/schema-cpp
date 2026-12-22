// Output schemas: a bound tool and its descriptor carry the schema of what a
// successful call returns, a tool that returns no value carries none, and a
// tool set hands whichever it is through.

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The guide's forecast example.
namespace weather {

enum class Unit { celsius, fahrenheit };

struct Reading {
  double degrees;
  Unit unit{Unit::celsius};
  std::optional<std::string> label;
};

[[= schemacpp::tool{"Get the forecast for a city"}]] inline Reading
    forecast(std::string city, std::int32_t days) {
  return Reading{.degrees = static_cast<double>(days),
                 .unit = Unit::celsius,
                 .label = std::move(city)};
}

} // namespace weather

namespace result_tools {

struct Caller {
  std::string user{};
};

// A result that contains itself: its schema is the `$ref` form.
struct Folder {
  std::vector<Folder> folders;
  std::string name;
};

// A result that holds a recursive type without being one: the `$defs` form.
struct Drive {
  Folder root;
};

struct Ticket {
  std::string title;
};

[[= schemacpp::tool{"Count"}]] inline std::int32_t count() { return 3; }

[[= schemacpp::tool{"Look a title up"}]] inline schemacpp::Result<Ticket>
    look_up(std::int32_t id) {
  if (id == 0) {
    return std::unexpected(schemacpp::tool_error("no ticket has id 0"));
  }
  return Ticket{.title = "Fix the lamp"};
}

[[= schemacpp::tool{"Do something"}]] inline void act() {}

[[= schemacpp::tool{"Try something"}]] inline schemacpp::Status attempt() { return {}; }

[[= schemacpp::tool{"List a folder"}]] inline Folder list(std::string name) {
  return Folder{.folders = {}, .name = std::move(name)};
}

[[= schemacpp::tool{"Mount a drive"}]] inline schemacpp::Result<Drive> mount() {
  return Drive{.root = Folder{.folders = {}, .name = "/"}};
}

[[= schemacpp::tool{"Return a document"}]] inline schemacpp::Json document() {
  return schemacpp::Json{.text = "[1, 2]"};
}

[[= schemacpp::tool{
    "Return a document, or refuse"}]] inline schemacpp::Result<schemacpp::Json>
    fetched() {
  return schemacpp::Json{.text = "null"};
}

[[= schemacpp::tool{
    "Return a title, if there is one"}]] inline std::optional<std::string>
    title() {
  return std::nullopt;
}

// The schema is of the value, whatever cv-qualifiers the return type carries.
[[= schemacpp::tool{"Return a constant ticket"}]] inline const Ticket fixed() {
  return Ticket{.title = "Fixed"};
}

[[= schemacpp::tool{
    "Return a ticket for the caller"}]] inline schemacpp::Result<const Ticket>
    mine(const Caller& caller) {
  return Ticket{.title = caller.user};
}

class Desk {
public:
  [[= schemacpp::tool{"Open a ticket"}]] Ticket open(std::string title) {
    ++opened_;
    return Ticket{.title = std::move(title)};
  }

  [[= schemacpp::tool{"Close every ticket"}]] void close_all() { opened_ = 0; }

  [[= schemacpp::tool{"Count the caller's tickets"}]] schemacpp::Result<std::int64_t>
      count(const Caller&) const {
    return opened_;
  }

  [[= schemacpp::tool{"Check the desk is open"}]] static schemacpp::Status check() {
    return {};
  }

private:
  std::int64_t opened_{};
};

inline constexpr std::string_view ticket_schema =
    R"({"additionalProperties":false,"properties":{"title":{"type":"string"}},)"
    R"("required":["title"],"type":"object"})";

} // namespace result_tools

// A type for the arguments and the result, with every sort of member that an input may
// leave out: encode writes all but the skipped null.
namespace written_tools {

using namespace schemacpp::annotations;

struct[[ = tag{"dot"}, = default_tag ]] Dot {
  int size{1};
};
struct[[= tag{"line"}]] Line {
  int length;
};

struct Stamp {
  int day{1};
};

struct Entry {
  int id;
  std::string state{"new"};
  std::optional<int> parent{};
  [[= skip_null]] std::optional<int> child{};
  [[= flatten]] Stamp stamp{};
  std::variant<Dot, Line> shape{};
  std::vector<Entry> replies{};
};

[[= schemacpp::tool{"Return the entry"}]] inline Entry echo(Entry entry) {
  return entry;
}

} // namespace written_tools

// One tool for each kind of result, by way of each type that is written as it.
namespace kind_tools {

using namespace schemacpp::annotations;

enum class Flag { up, down };

struct[[= tag{"dot"}]] Dot {};
struct[[= tag{"line"}]] Line {
  int length{1};
};

struct[[= transparent]] Name {
  std::string text;
};

[[= schemacpp::tool{"boolean"}]] inline bool truth() { return true; }

[[= schemacpp::tool{"number"}]] inline std::uint16_t small() { return 7; }
[[= schemacpp::tool{"number"}]] inline double ratio() { return 0.5; }
[[= schemacpp::tool{"number"}]] inline schemacpp::literal<3> three() { return {}; }

[[= schemacpp::tool{"string"}]] inline std::string text() { return "a"; }
[[= schemacpp::tool{"string"}]] inline Flag flag() { return Flag::down; }
[[= schemacpp::tool{"string"}]] inline std::vector<std::byte> bytes() {
  return {std::byte{1}};
}
[[= schemacpp::tool{"string"}]] inline schemacpp::literal<"yes"> yes() { return {}; }
[[= schemacpp::tool{"string"}]] inline schemacpp::Result<Name> name() {
  return Name{"a"};
}

[[= schemacpp::tool{"array"}]] inline std::vector<int> list() { return {1}; }
[[= schemacpp::tool{"array"}]] inline std::pair<int, bool> pair() { return {1, true}; }
[[= schemacpp::tool{"array"}]] inline schemacpp::JsonArray raw_array() { return {}; }

[[= schemacpp::tool{"object"}]] inline Line object() { return {}; }
[[= schemacpp::tool{"object"}]] inline std::map<std::string, int> map() {
  return {{"a", 1}};
}
[[= schemacpp::tool{"object"}]] inline schemacpp::JsonObject raw_object() { return {}; }
[[= schemacpp::tool{"object"}]] inline std::indirect<Line> indirect() {
  return std::indirect<Line>{};
}

// These have no `type` at the root of their schemas.
[[= schemacpp::tool{"none"}]] inline std::optional<int> maybe() { return 1; }
[[= schemacpp::tool{"none"}]] inline std::variant<int, std::string> either() {
  return 1;
}
[[= schemacpp::tool{"none"}]] inline std::variant<Dot, Line> shape() { return Dot{}; }
[[= schemacpp::tool{"none"}]] inline schemacpp::Json any() { return {"1"}; }
[[= schemacpp::tool{"none"}]] inline void nothing() {}
[[= schemacpp::tool{"none"}]] inline schemacpp::Status done() { return {}; }

} // namespace kind_tools

namespace {

[[nodiscard]] schemacpp::Json arguments(std::string text) {
  return schemacpp::Json{.text = std::move(text)};
}

// The text of a bound tool's output schema, or "none" when it has none: no
// schema is the word, so the two cannot be confused.
template <typename Context>
[[nodiscard]] std::string output_of(const schemacpp::BoundTool<Context>& tool) {
  return tool.output_schema ? tool.output_schema->text : std::string{"none"};
}

[[nodiscard]] std::string_view
kind_name(const std::optional<schemacpp::JsonKind> kind) {
  using enum schemacpp::JsonKind;
  if (!kind) {
    return "none";
  }
  switch (*kind) {
  case boolean:
    return "boolean";
  case signed_integer:
  case unsigned_integer:
  case number:
    return "number";
  case string:
    return "string";
  case array:
    return "array";
  case object:
    return "object";
  case null:
    return "null";
  }
  return "unknown";
}

// The `type` that a host finds at the root of a schema.
[[nodiscard]] std::string root_type(const std::string_view schema) {
  const auto parsed = schemacpp::JsonView::parse(schema);
  const auto type = parsed ? parsed->find("type") : std::nullopt;
  const std::string name{type ? type->string().value_or("none") : "none"};
  return name == "integer" ? "number" : name;
}

} // namespace

TEST_CASE("a bound tool carries the schema of what it returns") {
  const auto tools = schemacpp::bind<^^weather>();
  REQUIRE(tools.size() == 1);
  REQUIRE(tools[0].output_schema.has_value());
  // `unit` has an initializer, which no reader of a result has any use for.
  CHECK(tools[0].output_schema->text ==
        R"({"additionalProperties":false,"properties":{"degrees":{"type":"number"},)"
        R"("unit":{"enum":["celsius","fahrenheit"],"type":"string"},)"
        R"("label":{"anyOf":[{"type":"string"},{"type":"null"}]}},)"
        R"("required":["degrees","unit","label"],"type":"object"})");

  // The schema describes what a call answers with.
  const auto reading = tools[0].invoke(arguments(R"({"city":"Oslo","days":2})"));
  REQUIRE(reading);
  CHECK(reading->text == R"({"degrees":2,"label":"Oslo","unit":"celsius"})");
  CHECK(schemacpp::decode<weather::Reading>(*reading));
}

TEST_CASE("an output schema requires every member that is always written") {
  const auto tools = schemacpp::bind<^^written_tools>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].output_schema->text ==
        R"({"additionalProperties":false,"properties":{"id":{"type":"integer"},)"
        R"("state":{"type":"string"},)"
        R"("parent":{"anyOf":[{"type":"integer"},{"type":"null"}]},)"
        R"("child":{"anyOf":[{"type":"integer"},{"type":"null"}]},)"
        R"("day":{"type":"integer"},)"
        R"("shape":{"anyOf":[)"
        R"({"additionalProperties":false,"properties":{)"
        R"("type":{"enum":["dot"],"type":"string"},"size":{"type":"integer"}},)"
        R"("required":["type","size"],"type":"object"},)"
        R"({"additionalProperties":false,"properties":{)"
        R"("type":{"enum":["line"],"type":"string"},"length":{"type":"integer"}},)"
        R"("required":["type","length"],"type":"object"}]},)"
        R"("replies":{"items":{"$ref":"#"},"type":"array"}},)"
        R"("required":["id","state","parent","day","shape","replies"],)"
        R"("type":"object"})");
  // The same type as an input keeps its defaults.
  CHECK(tools[0].input_schema.text == schemacpp::schema_v<written_tools::Entry>);
  CHECK(tools[0].input_schema.text.contains(R"("required":["id"])"));

  // The least that encode writes.
  const auto least = tools[0].invoke(R"({"id":1})");
  REQUIRE(least);
  CHECK(least->text == R"({"day":1,"id":1,"parent":null,"replies":[],)"
                       R"("shape":{"size":1,"type":"dot"},"state":"new"})");
}

TEST_CASE("an output schema is of the value a function returns, alone or in a Result") {
  using result_tools::Caller;
  const auto tools = schemacpp::bind<^^result_tools, Caller>();
  REQUIRE(tools.size() == 11);

  SECTION("a value") {
    CHECK(tools[0].name == "count");
    CHECK(output_of(tools[0]) == schemacpp::schema_v<std::int32_t>);
    CHECK(output_of(tools[0]) == R"({"type":"integer"})");
  }
  SECTION("a Result of a value") {
    CHECK(tools[1].name == "look_up");
    CHECK(output_of(tools[1]) == result_tools::ticket_schema);
    // A refusal is not a result, so the schema says nothing of it.
    CHECK_FALSE(tools[1].invoke(Caller{}, arguments(R"({"id":0})")));
  }
  SECTION("void and Status have none") {
    CHECK(tools[2].name == "act");
    CHECK_FALSE(tools[2].output_schema.has_value());
    CHECK(tools[3].name == "attempt");
    CHECK_FALSE(tools[3].output_schema.has_value());
    // What such a tool answers with is an acknowledgment.
    CHECK(tools[2].invoke(Caller{}, arguments("{}"))->text == "{}");
    CHECK(tools[3].invoke(Caller{}, arguments("{}"))->text == "{}");
  }
  SECTION("a recursive result") {
    CHECK(tools[4].name == "list");
    CHECK(output_of(tools[4]) == schemacpp::schema_v<result_tools::Folder>);
    CHECK(output_of(tools[4]) ==
          R"({"additionalProperties":false,"properties":{"folders":{"items":{)"
          R"("$ref":"#"},"type":"array"},"name":{"type":"string"}},)"
          R"("required":["folders","name"],"type":"object"})");
    CHECK(tools[5].name == "mount");
    CHECK(output_of(tools[5]) == schemacpp::schema_v<result_tools::Drive>);
    CHECK(output_of(tools[5]) ==
          R"({"$defs":{"result_tools.Folder":{"additionalProperties":false,)"
          R"("properties":{"folders":{"items":{"$ref":"#/$defs/result_tools.Folder"},)"
          R"("type":"array"},"name":{"type":"string"}},"required":["folders","name"],)"
          R"("type":"object"}},"additionalProperties":false,"properties":{"root":{)"
          R"("$ref":"#/$defs/result_tools.Folder"}},"required":["root"],)"
          R"("type":"object"})");
  }
  SECTION("a Json is any value, which is a schema, not the lack of one") {
    CHECK(tools[6].name == "document");
    REQUIRE(tools[6].output_schema.has_value());
    CHECK(tools[6].output_schema->text == "{}");
    CHECK(tools[7].name == "fetched");
    CHECK(output_of(tools[7]) == "{}");
  }
  SECTION("an optional value") {
    CHECK(tools[8].name == "title");
    CHECK(output_of(tools[8]) == R"({"anyOf":[{"type":"string"},{"type":"null"}]})");
  }
  SECTION("a const value, alone or in a Result") {
    CHECK(tools[9].name == "fixed");
    CHECK(output_of(tools[9]) == result_tools::ticket_schema);
    CHECK(tools[10].name == "mine");
    CHECK(output_of(tools[10]) == result_tools::ticket_schema);
  }
}

TEST_CASE("a context is no part of a tool's output schema") {
  using result_tools::Caller;
  const auto tools = schemacpp::bind<^^result_tools::mine, Caller>();
  REQUIRE(tools.size() == 1);
  CHECK(output_of(tools[0]) == result_tools::ticket_schema);
  CHECK(
      tools[0].input_schema.text ==
      R"({"additionalProperties":false,"properties":{},"required":[],"type":"object"})");

  const auto mine = tools[0].invoke(Caller{.user = "ada"}, arguments("{}"));
  REQUIRE(mine);
  CHECK(mine->text == R"({"title":"ada"})");
}

TEST_CASE("a toolbox's member tools carry their output schemas") {
  using result_tools::Caller;
  using result_tools::Desk;
  const auto tools = schemacpp::bind<Caller>(std::make_shared<Desk>());
  REQUIRE(tools.size() == 4);

  CHECK(tools[0].name == "open");
  CHECK(output_of(tools[0]) == result_tools::ticket_schema);
  CHECK(tools[1].name == "close_all");
  CHECK(output_of(tools[1]) == "none");
  CHECK(tools[2].name == "count");
  CHECK(output_of(tools[2]) == schemacpp::schema_v<std::int64_t>);
  CHECK(tools[3].name == "check");
  CHECK(output_of(tools[3]) == "none");

  // A toolbox bound without a context has the same results.
  const auto plain = schemacpp::bind(std::make_shared<Desk>());
  REQUIRE(plain.size() == 4);
  CHECK(output_of(plain[0]) == result_tools::ticket_schema);
  CHECK(output_of(plain[2]) == schemacpp::schema_v<std::int64_t>);
}

TEST_CASE("descriptors hold the output schemas that binding gives the tools") {
  using result_tools::Caller;
  using result_tools::Desk;

  static constexpr auto described = schemacpp::describe<^^result_tools, Caller>();
  static_assert(described.size() == 11);
  static_assert(described[0].output_schema == schemacpp::schema_v<std::int32_t>);
  static_assert(described[1].output_schema == result_tools::ticket_schema);
  // Empty when the tool returns no value.
  static_assert(described[2].output_schema.empty());
  static_assert(described[3].output_schema.empty());
  static_assert(described[4].output_schema ==
                schemacpp::schema_v<result_tools::Folder>);
  static_assert(described[5].output_schema == schemacpp::schema_v<result_tools::Drive>);
  static_assert(described[6].output_schema == "{}");
  static_assert(described[10].output_schema == result_tools::ticket_schema);

  static constexpr auto desk = schemacpp::describe<Desk, Caller>();
  static_assert(desk.size() == 4);
  static_assert(desk[0].output_schema == result_tools::ticket_schema);
  static_assert(desk[1].output_schema.empty());
  static_assert(desk[2].output_schema == schemacpp::schema_v<std::int64_t>);
  static_assert(desk[3].output_schema.empty());

  const auto bound = schemacpp::bind<^^result_tools, Caller>();
  REQUIRE(bound.size() == described.size());
  for (std::size_t index = 0; index < described.size(); ++index) {
    INFO(described[index].name);
    CHECK(bound[index].output_schema.has_value() ==
          !described[index].output_schema.empty());
    if (bound[index].output_schema) {
      CHECK(bound[index].output_schema->text == described[index].output_schema);
    }
  }
}

TEST_CASE("a tool knows the kind of its results") {
  using schemacpp::SchemaMode;
  static constexpr auto described = schemacpp::describe<^^kind_tools>();
  static constexpr auto compact =
      schemacpp::describe<^^kind_tools, SchemaMode::compact>();
  const auto bound = schemacpp::bind<^^kind_tools>();
  REQUIRE(bound.size() == 22);
  for (std::size_t index = 0; index < bound.size(); ++index) {
    const auto& tool = bound[index];
    CAPTURE(tool.name);
    // Each description above names the kind.
    CHECK(kind_name(tool.output_kind) == tool.description);
    CHECK(described[index].output_kind == tool.output_kind);
    CHECK(root_type(described[index].output_schema) == tool.description);
    CHECK(root_type(compact[index].output_schema) == tool.description);
    const auto result = tool.invoke("{}");
    REQUIRE(result);
    if (tool.output_kind) {
      CHECK(kind_name(schemacpp::JsonView::parse(*result).value().kind()) ==
            tool.description);
    }
  }

  // The root of a recursive schema has its `type` too.
  const auto recursive = schemacpp::bind<^^result_tools::list>();
  CHECK(recursive[0].output_kind == schemacpp::JsonKind::object);
  CHECK(root_type(recursive[0].output_schema->text) == "object");
  const auto made = schemacpp::make_tool<result_tools::Ticket>(
      "size", "Measure a ticket",
      [](result_tools::Ticket ticket) { return ticket.title.size(); });
  CHECK(made.output_kind == schemacpp::JsonKind::number);
}

TEST_CASE("a tool set hands output schemas through unchanged") {
  auto made = schemacpp::ToolSet<result_tools::Caller>::make(
      schemacpp::bind<^^result_tools, result_tools::Caller>());
  REQUIRE(made);

  const auto* const look_up = made->find("look_up");
  REQUIRE(look_up != nullptr);
  CHECK(output_of(*look_up) == result_tools::ticket_schema);
  const auto* const act = made->find("act");
  REQUIRE(act != nullptr);
  CHECK_FALSE(act->output_schema.has_value());
  CHECK(output_of(made->tools()[6]) == "{}");

  const auto released = made->release();
  REQUIRE(released.size() == 11);
  CHECK(output_of(released[1]) == result_tools::ticket_schema);
  CHECK(output_of(released[2]) == "none");
}

TEST_CASE("a tool built by hand may leave its output schema empty or supply one") {
  using result_tools::Ticket;
  auto next_id = std::make_shared<std::atomic<std::int64_t>>(1);

  std::vector<schemacpp::BoundTool<>> tools{};
  // bind_handler() returns the handler alone, so the host fills in the rest.
  tools.push_back(schemacpp::BoundTool<>{
      .name = "open_ticket",
      .description = "Open a ticket",
      .input_schema =
          schemacpp::Json{.text = std::string{schemacpp::input_schema_v<Ticket>}},
      .output_schema =
          schemacpp::Json{.text = std::string{schemacpp::schema_v<std::int64_t>}},
      .invoke = schemacpp::bind_handler<Ticket>(
          [next_id](Ticket) { return next_id->fetch_add(1); }),
  });
  tools.push_back(schemacpp::BoundTool<>{
      .name = "peek_ticket",
      .invoke = schemacpp::bind_handler<Ticket>(
          [next_id](Ticket) { return next_id->load(); }),
  });

  const auto set = schemacpp::ToolSet<>::make(std::move(tools));
  REQUIRE(set);
  CHECK(output_of(*set->find("open_ticket")) == R"({"type":"integer"})");
  CHECK_FALSE(set->find("peek_ticket")->output_schema.has_value());

  const auto opened = set->invoke("open_ticket", arguments(R"({"title":"Fix"})"));
  REQUIRE(opened);
  CHECK(opened->text == "1");
  const auto peeked = set->invoke("peek_ticket", arguments(R"({"title":"Fix"})"));
  REQUIRE(peeked);
  CHECK(peeked->text == "2");
}
