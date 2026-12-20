// One owning domain type is checked through the same representation at every path.
#include "mentions.hpp"
#include "multi_tu/domain.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace counted {
// Counts its conversions, to show which bounds apply before any of them run.
class Ticket {
public:
  explicit Ticket(const int number) : number_{number} {}
  [[nodiscard]] int number() const { return number_; }

private:
  int number_;
};
inline int conversions{};
} // namespace counted

template <> struct scrydantic::adapter<counted::Ticket> {
  using wire_type = int;
  static scrydantic::Result<counted::Ticket> from_wire(const int wire) {
    ++counted::conversions;
    return counted::Ticket{wire};
  }
  static scrydantic::Result<int> to_wire(const counted::Ticket& value) {
    return value.number();
  }
};

namespace forest {
// A recursive template needs a definition name for each argument type.
template <typename Data> struct Tree {
  Data data;
  std::vector<Tree> children;
};
struct Forest {
  Tree<std::optional<catalog::Id>> root;
};
struct Literals {
  Tree<scrydantic::literal<"2.0">> version;
  Tree<scrydantic::literal<"a_b">> underscore;
  Tree<scrydantic::literal<"a.b">> dot;
  Tree<scrydantic::literal<-3>> negative;
  Tree<scrydantic::literal<std::int64_t{-3}>> wide;
  Tree<scrydantic::literal<true>> flag;
};

static_assert(scrydantic::SupportedValue<Forest>);
static_assert(scrydantic::SupportedValue<Literals>);
static_assert(mentions(scrydantic::schema_v<Forest>,
                       R"("$ref":"#/$defs/forest.Tree-optional-catalog.Id")"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-string-2_2e0":)"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-string-a_5fb":)"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-string-a_2eb":)"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-int32-minus3":)"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-int64-minus3":)"));
static_assert(mentions(scrydantic::schema_v<Literals>,
                       R"("forest.Tree-literal-bool-true":)"));
} // namespace forest

namespace {
using catalog::Id;
using scrydantic::IssueKind;

struct Item {
  Id id = Id::load("id-1");
};

struct Directory {
  Id primary = Id::load("id-2");
  std::optional<Id> backup{};
  std::vector<Id> others{};
  std::map<std::string, Id> named{};
};

static_assert(!std::is_default_constructible_v<Id>);
static_assert(scrydantic::SupportedValue<Id>);
static_assert(scrydantic::Decodable<Id>);
static_assert(scrydantic::Encodable<Id>);
static_assert(!scrydantic::ToolArguments<Id>);
static_assert(scrydantic::SupportedValue<Directory>);
static_assert(scrydantic::schema_v<Id> == scrydantic::schema_v<catalog::IdText>);
static_assert(
    scrydantic::schema_v<Id> ==
    R"({"format":"catalog-id","maxLength":12,"minLength":4,"type":"string"})");

void one_issue(const scrydantic::Error& error, IssueKind kind, std::string_view path) {
  REQUIRE(error.issues.size() == 1);
  CHECK(error.issues.front().kind == kind);
  CHECK(scrydantic::json_path(error.issues.front().path) == path);
}

TEST_CASE("an adapter constructs an owning value after checking its wire type") {
  const auto decoded = scrydantic::decode<Id>(R"("id-7")");
  REQUIRE(decoded);
  CHECK(decoded->text() == "id-7");
  CHECK(scrydantic::validate(*decoded));
  const auto encoded = scrydantic::encode(*decoded);
  REQUIRE(encoded);
  CHECK(encoded->text == R"("id-7")");
  const auto from_view =
      scrydantic::decode<Item>(scrydantic::JsonView::parse(R"({"id":"id-8"})").value());
  REQUIRE(from_view);
  CHECK(from_view->id.text() == "id-8");
  const auto item = scrydantic::encode_checked(*from_view);
  REQUIRE(item);
  CHECK(item->text == R"({"id":"id-8"})");
  CHECK_FALSE(scrydantic::schema_v<Item>.contains("default"));
  CHECK(scrydantic::schema_v<Item>.contains(scrydantic::schema_v<Id>));
}

TEST_CASE("an items maximum rejects an oversized array before any conversion") {
  struct Queue {
    [[= scrydantic::items{.max = 4}]] std::vector<counted::Ticket> tickets;
    [[ = scrydantic::items{.max = 2},
       = scrydantic::default_on_error ]] std::optional<std::vector<counted::Ticket>>
        spare{};
  };
  std::string many{"["};
  for (int i = 0; i < 1000; ++i) {
    many += (i == 0 ? "" : ",") + std::to_string(i);
  }
  many += "]";
  counted::conversions = 0;
  const auto oversized = scrydantic::decode<Queue>(R"({"tickets":)" + many + "}");
  REQUIRE_FALSE(oversized);
  one_issue(oversized.error(), IssueKind::violated_constraint, "$.tickets");
  CHECK(oversized.error().message == "$.tickets must have at most 4 items");
  CHECK(counted::conversions == 0);

  const auto recovered =
      scrydantic::decode<Queue>(R"({"tickets":[1,2,3,4],"spare":)" + many + "}");
  REQUIRE(recovered);
  CHECK_FALSE(recovered->spare);
  CHECK(counted::conversions == 4);

  const auto quoted = scrydantic::decode<Queue>(R"({"tickets":"[1,2,3,4,5]"})",
                                                {.coerce_structures = true});
  REQUIRE_FALSE(quoted);
  CHECK(quoted.error().message == "$.tickets must have at most 4 items");
  CHECK(counted::conversions == 4);
  const auto wrong = scrydantic::decode<Queue>(R"({"tickets":{}})");
  REQUIRE_FALSE(wrong);
  one_issue(wrong.error(), IssueKind::wrong_type, "$.tickets");
  CHECK(scrydantic::decode<Queue>(R"({"tickets":[],"spare":null})"));
}

TEST_CASE("adapter failures distinguish syntax, type, constraints and conversion") {
  const auto invalid = scrydantic::decode<Id>("{");
  REQUIRE_FALSE(invalid);
  one_issue(invalid.error(), IssueKind::invalid_json, "$");
  const auto wrong = scrydantic::decode<Id>("7");
  REQUIRE_FALSE(wrong);
  one_issue(wrong.error(), IssueKind::wrong_type, "$");
  const auto short_id = scrydantic::decode<Id>(R"("bad")");
  REQUIRE_FALSE(short_id);
  one_issue(short_id.error(), IssueKind::violated_constraint, "$");
  const auto rejected = scrydantic::decode<Id>(R"("no-1")");
  REQUIRE_FALSE(rejected);
  one_issue(rejected.error(), IssueKind::failed_check, "$");
  CHECK(rejected.error().model_message == "$ must start with id-");
  CHECK(rejected.error().message == "$ invalid catalog prefix");
  const auto nested = scrydantic::decode<Item>(R"({"id":"no-2"})");
  REQUIRE_FALSE(nested);
  one_issue(nested.error(), IssueKind::failed_check, "$.id");
  CHECK(nested.error().model_message == "$.id must start with id-");
  CHECK(nested.error().message == "$.id invalid catalog prefix");
}

TEST_CASE("outbound adapter failures preserve paths and host confidentiality") {
  const auto invalid = Id::load("x");
  const auto status = scrydantic::validate(invalid);
  REQUIRE_FALSE(status);
  one_issue(status.error(), IssueKind::violated_constraint, "$");
  CHECK_FALSE(scrydantic::encode_checked(invalid));
  CHECK(scrydantic::encode(invalid)); // The same unchecked policy as ordinary fields.
  const auto hidden = Id::load("id-hidden");
  const auto rejected = scrydantic::encode(hidden);
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$ private row in the catalog");
  CHECK(rejected.error().model_message.empty());
  const Item item{hidden};
  const auto checked = scrydantic::validate(item);
  REQUIRE_FALSE(checked);
  one_issue(checked.error(), IssueKind::failed_check, "$.id");
  CHECK(checked.error().model_message == "$.id cannot be exported");
  const auto encoded = scrydantic::encode_verbatim(item);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == "$.id private row in the catalog");
  CHECK(encoded.error().model_message.empty());
  std::string output{"prefix"};
  CHECK_FALSE(scrydantic::encode_into(item, output));
  CHECK(output == "prefix");
}

TEST_CASE("an adapted ID composes with options, arrays, maps and variant selection") {
  const std::string input =
      R"({"backup":"id-4","named":{"a":"id-1"},"others":["id-3"],"primary":"id-5"})";
  const auto all = scrydantic::decode<Directory>(input);
  REQUIRE(all);
  REQUIRE(all->backup);
  CHECK(all->backup->text() == "id-4");
  CHECK(all->named.at("a").text() == "id-1");
  REQUIRE(all->others.size() == 1);
  CHECK(all->others.front().text() == "id-3");
  CHECK(all->primary.text() == "id-5");
  const auto json = scrydantic::encode_checked(*all);
  REQUIRE(json);
  CHECK(json->text == input);
  const auto invalid = scrydantic::decode<Directory>(
      R"({"backup":null,"others":["id-1","no-2"],"named":{"a/b":"no-3"}})");
  REQUIRE_FALSE(invalid);
  REQUIRE(invalid.error().issues.size() == 2);
  CHECK(scrydantic::json_pointer(invalid.error().issues[0].path) == "/others/1");
  CHECK(scrydantic::json_pointer(invalid.error().issues[1].path) == "/named/a~1b");
  const auto value = scrydantic::decode<std::variant<int, Id>>(R"("id-2")");
  REQUIRE(value);
  CHECK(std::get<Id>(*value).text() == "id-2");
  static_assert(!scrydantic::SupportedValue<std::variant<std::string, Id>>);
}

TEST_CASE("adapted fields preserve patch presence and transactional validation") {
  using Patch = scrydantic::patch_t<Directory>;
  Directory items{.backup = Id::load("id-1")};
  const auto omitted = scrydantic::decode<Patch>("{}");
  REQUIRE(omitted);
  REQUIRE(scrydantic::apply_patch(items, *omitted));
  CHECK(items.backup == Id::load("id-1"));
  const auto changes = scrydantic::decode<Patch>(R"({"backup":null,"primary":"id-3"})");
  REQUIRE(changes);
  REQUIRE(scrydantic::apply_patch(items, *changes));
  CHECK_FALSE(items.backup);
  CHECK(items.primary.text() == "id-3");
  Patch bad{};
  scrydantic::set_field(bad.primary, Id::load("x"));
  const auto rejected = scrydantic::apply_patch(items, std::move(bad));
  REQUIRE_FALSE(rejected);
  one_issue(rejected.error(), IssueKind::violated_constraint, "$.primary");
  CHECK(items.primary.text() == "id-3");
  const auto difference = scrydantic::diff(Directory{}, items);
  REQUIRE(difference.primary);
  CHECK(difference.primary->text() == "id-3");
}

} // namespace

namespace catalog_tools {
inline int calls{};

[[= scrydantic::tool{"Find a catalog item"}]] inline catalog::Id lookup(Item item) {
  ++calls;
  return item.id;
}

[[= scrydantic::tool{"Use the current item by default"}]] inline catalog::Id
    current(catalog::Id id = catalog::Id::load("id-d")) {
  return id;
}
} // namespace catalog_tools

namespace invalid_adapters {
template <int N> struct Domain {
  Domain() {}
};
struct Aggregate {
  int n;
};
[[= scrydantic::tool{"Needs a default"}]] void missing(catalog::Id id);
} // namespace invalid_adapters

template <> struct scrydantic::adapter<invalid_adapters::Aggregate> {};
template <> struct scrydantic::adapter<invalid_adapters::Domain<0>> {};

template <int N> struct scrydantic::adapter<invalid_adapters::Domain<N>> {
  using T = invalid_adapters::Domain<N>;
  using wire_type = std::conditional_t<N == 1, std::string_view,
                                       std::conditional_t<N == 2, std::vector<T>, int>>;
  static std::conditional_t<N == 3, T, scrydantic::Result<T>> from_wire(wire_type);
  static std::conditional_t<N == 4, int, scrydantic::Result<wire_type>>
  to_wire(const T&);
};

template <> struct scrydantic::adapter<invalid_adapters::Domain<5>> {
  using wire_type = std::optional<int>;
  static scrydantic::Result<invalid_adapters::Domain<5>> from_wire(wire_type);
  static scrydantic::Result<wire_type> to_wire(const invalid_adapters::Domain<5>&);
};

namespace {
using Nullable = invalid_adapters::Domain<5>;
struct[[= scrydantic::transparent]] Box {
  Nullable value;
};

static_assert(scrydantic::SupportedValue<Nullable>);
static_assert(!scrydantic::SupportedValue<std::optional<Nullable>>);
static_assert(!scrydantic::SupportedValue<std::optional<Box>>);
static_assert(!scrydantic::SupportedValue<std::optional<std::indirect<Nullable>>>);

TEST_CASE("adapter definitions fail concept checks with a targeted diagnostic") {
  using namespace invalid_adapters;
  static_assert(!scrydantic::SupportedValue<Aggregate>);
  static_assert(!scrydantic::SupportedValue<Domain<0>>);
  static_assert(!scrydantic::Encodable<Domain<1>>);
  static_assert(!scrydantic::SupportedValue<Domain<2>>);
  static_assert(!scrydantic::Decodable<Domain<3>>);
  static_assert(!scrydantic::Encodable<Domain<4>>);
  CHECK(scrydantic::supported_value_diagnostic<Aggregate>().contains("conflicts"));
  CHECK(scrydantic::supported_value_diagnostic<Domain<0>>().contains("wire_type"));
  CHECK(scrydantic::supported_value_diagnostic<Domain<1>>().contains("borrowed text"));
  CHECK(scrydantic::supported_value_diagnostic<Domain<2>>().contains("cyclic"));
  CHECK(scrydantic::supported_value_diagnostic<Domain<3>>().contains("from_wire"));
  CHECK(scrydantic::supported_value_diagnostic<Domain<4>>().contains("to_wire"));
  CHECK(scrydantic::tools_diagnostic<^^missing>().contains("default-constructible"));
}

TEST_CASE("adapted inputs and results use the same schema and stage as bound tools") {
  using scrydantic::ErrorStage;
  constexpr auto catalog = scrydantic::describe<^^catalog_tools>();
  static_assert(catalog[0].input_schema == scrydantic::input_schema_v<Item>);
  static_assert(catalog[0].output_schema == scrydantic::schema_v<Id>);
  const auto tools = scrydantic::bind<^^catalog_tools>();
  REQUIRE(tools.size() == 2);
  for (std::size_t index = 0; index < tools.size(); ++index) {
    CHECK(tools[index].input_schema.text == catalog[index].input_schema);
    REQUIRE(tools[index].output_schema);
    CHECK(tools[index].output_schema->text == catalog[index].output_schema);
  }
  catalog_tools::calls = 0;
  const auto bad = tools[0].invoke(R"({"id":"no-1"})");
  REQUIRE_FALSE(bad);
  CHECK(bad.error().stage == ErrorStage::arguments);
  CHECK(bad.error().model_message == "$.id must start with id-");
  CHECK(catalog_tools::calls == 0);
  const auto view = scrydantic::JsonView::parse(R"({"id":"id-7"})").value();
  const auto ok = tools[0].invoke(view);
  REQUIRE(ok);
  CHECK(ok->text == R"("id-7")");
  CHECK(catalog_tools::calls == 1);
  const auto hidden = tools[0].invoke(R"({"id":"id-hidden"})");
  REQUIRE_FALSE(hidden);
  CHECK(hidden.error().stage == ErrorStage::result_validation);
  CHECK(hidden.error().message == "result $ private row in the catalog");
  CHECK(hidden.error().model_message.empty());
  CHECK(hidden.error().issues.empty());
  CHECK(catalog_tools::calls == 2);
  const auto omitted = tools[1].invoke("{}");
  REQUIRE(omitted);
  CHECK(omitted->text == R"("id-d")");
  const auto supplied = tools[1].invoke(view);
  REQUIRE(supplied);
  CHECK(supplied->text == R"("id-7")");
}

class Payload {
public:
  explicit Payload(scrydantic::Json raw) : value{std::move(raw)} {}
  scrydantic::Json value;
};
} // namespace

template <> struct scrydantic::adapter<Payload> {
  using wire_type = scrydantic::Json;
  static scrydantic::Result<Payload> from_wire(wire_type wire) {
    return Payload{std::move(wire)};
  }
  static scrydantic::Result<wire_type> to_wire(const Payload& payload) {
    return payload.value;
  }
};

TEST_CASE("the wire type controls canonical and verbatim spelling with an adapter") {
  constexpr auto input = R"({ "z":1, "a":2 })";
  auto payload = scrydantic::decode<Payload>(input);
  REQUIRE(payload);
  const auto canonical = scrydantic::encode(*payload);
  const auto verbatim = scrydantic::encode_verbatim(*payload);
  REQUIRE(canonical);
  REQUIRE(verbatim);
  CHECK(canonical->text == R"({"a":2,"z":1})");
  CHECK(verbatim->text == input);
  REQUIRE(scrydantic::encode_into(*payload, payload->value.text));
  CHECK(payload->value.text == std::string{input} + canonical->text);
}
