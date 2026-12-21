// One owning domain type is checked through the same representation at every path.
#include "mentions.hpp"
#include "multi_tu/domain.hpp"
#include "test_helpers.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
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

template <> struct schemacpp::adapter<counted::Ticket> {
  using wire_type = int;
  static schemacpp::Result<counted::Ticket> from_wire(const int wire) {
    ++counted::conversions;
    return counted::Ticket{wire};
  }
  static schemacpp::Result<int> to_wire(const counted::Ticket& value) {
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
  Tree<schemacpp::literal<"2.0">> version;
  Tree<schemacpp::literal<"a_b">> underscore;
  Tree<schemacpp::literal<"a.b">> dot;
  Tree<schemacpp::literal<-3>> negative;
  Tree<schemacpp::literal<std::int64_t{-3}>> wide;
  Tree<schemacpp::literal<true>> flag;
};

static_assert(schemacpp::SupportedValue<Forest>);
static_assert(schemacpp::SupportedValue<Literals>);
static_assert(mentions(schemacpp::schema_v<Forest>,
                       R"("$ref":"#/$defs/forest.Tree-optional-catalog.Id")"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-string-2_2e0":)"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-string-a_5fb":)"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-string-a_2eb":)"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-int32-minus3":)"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-int64-minus3":)"));
static_assert(mentions(schemacpp::schema_v<Literals>,
                       R"("forest.Tree-literal-bool-true":)"));
} // namespace forest

namespace {
using catalog::Id;
using schemacpp::IssueKind;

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
static_assert(schemacpp::SupportedValue<Id>);
static_assert(schemacpp::Decodable<Id>);
static_assert(schemacpp::Encodable<Id>);
static_assert(!schemacpp::ToolArguments<Id>);
static_assert(schemacpp::SupportedValue<Directory>);
static_assert(schemacpp::schema_v<Id> == schemacpp::schema_v<catalog::IdText>);
static_assert(
    schemacpp::schema_v<Id> ==
    R"({"format":"catalog-id","maxLength":12,"minLength":4,"type":"string"})");

using test_helpers::expect_one_issue;

TEST_CASE("an adapter constructs an owning value after checking its wire type") {
  const auto decoded = schemacpp::decode<Id>(R"("id-7")");
  REQUIRE(decoded);
  CHECK(decoded->text() == "id-7");
  CHECK(schemacpp::validate(*decoded));
  const auto encoded = schemacpp::encode(*decoded);
  REQUIRE(encoded);
  CHECK(encoded->text == R"("id-7")");
  const auto from_view =
      schemacpp::decode<Item>(schemacpp::JsonView::parse(R"({"id":"id-8"})").value());
  REQUIRE(from_view);
  CHECK(from_view->id.text() == "id-8");
  const auto item = schemacpp::encode_checked(*from_view);
  REQUIRE(item);
  CHECK(item->text == R"({"id":"id-8"})");
  CHECK_FALSE(schemacpp::schema_v<Item>.contains("default"));
  CHECK(schemacpp::schema_v<Item>.contains(schemacpp::schema_v<Id>));
}

TEST_CASE("an items maximum rejects an oversized array before any conversion") {
  struct Queue {
    [[= schemacpp::items{.max = 4}]] std::vector<counted::Ticket> tickets;
    [[ = schemacpp::items{.max = 2},
       = schemacpp::default_on_error ]] std::optional<std::vector<counted::Ticket>>
        spare{};
  };
  std::string many{"["};
  for (int i = 0; i < 1000; ++i) {
    many += (i == 0 ? "" : ",") + std::to_string(i);
  }
  many += "]";
  counted::conversions = 0;
  const auto oversized = schemacpp::decode<Queue>(R"({"tickets":)" + many + "}");
  REQUIRE_FALSE(oversized);
  expect_one_issue(oversized.error(), IssueKind::violated_constraint, "$.tickets");
  CHECK(oversized.error().message == "$.tickets must have at most 4 items");
  CHECK(counted::conversions == 0);

  const auto recovered =
      schemacpp::decode<Queue>(R"({"tickets":[1,2,3,4],"spare":)" + many + "}");
  REQUIRE(recovered);
  CHECK_FALSE(recovered->spare);
  CHECK(counted::conversions == 4);

  const auto quoted = schemacpp::decode<Queue>(R"({"tickets":"[1,2,3,4,5]"})",
                                               {.coerce_structures = true});
  REQUIRE_FALSE(quoted);
  CHECK(quoted.error().message == "$.tickets must have at most 4 items");
  CHECK(counted::conversions == 4);
  const auto wrong = schemacpp::decode<Queue>(R"({"tickets":{}})");
  REQUIRE_FALSE(wrong);
  expect_one_issue(wrong.error(), IssueKind::wrong_type, "$.tickets");
  CHECK(schemacpp::decode<Queue>(R"({"tickets":[],"spare":null})"));
}

TEST_CASE("adapter failures distinguish syntax, type, constraints and conversion") {
  const auto invalid = schemacpp::decode<Id>("{");
  REQUIRE_FALSE(invalid);
  expect_one_issue(invalid.error(), IssueKind::invalid_json, "$");
  const auto wrong = schemacpp::decode<Id>("7");
  REQUIRE_FALSE(wrong);
  expect_one_issue(wrong.error(), IssueKind::wrong_type, "$");
  const auto short_id = schemacpp::decode<Id>(R"("bad")");
  REQUIRE_FALSE(short_id);
  expect_one_issue(short_id.error(), IssueKind::violated_constraint, "$");
  const auto rejected = schemacpp::decode<Id>(R"("no-1")");
  REQUIRE_FALSE(rejected);
  expect_one_issue(rejected.error(), IssueKind::failed_check, "$");
  CHECK(rejected.error().model_message == "$ must start with id-");
  CHECK(rejected.error().message == "$ invalid catalog prefix");
  const auto nested = schemacpp::decode<Item>(R"({"id":"no-2"})");
  REQUIRE_FALSE(nested);
  expect_one_issue(nested.error(), IssueKind::failed_check, "$.id");
  CHECK(nested.error().model_message == "$.id must start with id-");
  CHECK(nested.error().message == "$.id invalid catalog prefix");
}

TEST_CASE("outbound adapter failures preserve paths and host confidentiality") {
  const auto invalid = Id::load("x");
  const auto status = schemacpp::validate(invalid);
  REQUIRE_FALSE(status);
  expect_one_issue(status.error(), IssueKind::violated_constraint, "$");
  CHECK_FALSE(schemacpp::encode_checked(invalid));
  CHECK(schemacpp::encode(invalid)); // The same unchecked policy as ordinary fields.
  const auto hidden = Id::load("id-hidden");
  const auto rejected = schemacpp::encode(hidden);
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$ private row in the catalog");
  CHECK(rejected.error().model_message.empty());
  const Item item{hidden};
  const auto checked = schemacpp::validate(item);
  REQUIRE_FALSE(checked);
  expect_one_issue(checked.error(), IssueKind::failed_check, "$.id");
  CHECK(checked.error().model_message == "$.id cannot be exported");
  const auto encoded = schemacpp::encode_verbatim(item);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message == "$.id private row in the catalog");
  CHECK(encoded.error().model_message.empty());
  std::string output{"prefix"};
  CHECK_FALSE(schemacpp::encode_into(item, output));
  CHECK(output == "prefix");
}

TEST_CASE("an adapted ID composes with options, arrays, maps and variant selection") {
  const std::string input =
      R"({"backup":"id-4","named":{"a":"id-1"},"others":["id-3"],"primary":"id-5"})";
  const auto all = schemacpp::decode<Directory>(input);
  REQUIRE(all);
  REQUIRE(all->backup);
  CHECK(all->backup->text() == "id-4");
  CHECK(all->named.at("a").text() == "id-1");
  REQUIRE(all->others.size() == 1);
  CHECK(all->others.front().text() == "id-3");
  CHECK(all->primary.text() == "id-5");
  const auto json = schemacpp::encode_checked(*all);
  REQUIRE(json);
  CHECK(json->text == input);
  const auto invalid = schemacpp::decode<Directory>(
      R"({"backup":null,"others":["id-1","no-2"],"named":{"a/b":"no-3"}})");
  REQUIRE_FALSE(invalid);
  REQUIRE(invalid.error().issues.size() == 2);
  CHECK(schemacpp::json_pointer(invalid.error().issues[0].path) == "/others/1");
  CHECK(schemacpp::json_pointer(invalid.error().issues[1].path) == "/named/a~1b");
  const auto value = schemacpp::decode<std::variant<int, Id>>(R"("id-2")");
  REQUIRE(value);
  CHECK(std::get<Id>(*value).text() == "id-2");
  static_assert(!schemacpp::SupportedValue<std::variant<std::string, Id>>);
}

TEST_CASE("adapted fields preserve patch presence and transactional validation") {
  using Patch = schemacpp::patch_t<Directory>;
  Directory items{.backup = Id::load("id-1")};
  const auto omitted = schemacpp::decode<Patch>("{}");
  REQUIRE(omitted);
  REQUIRE(schemacpp::apply_patch(items, *omitted));
  CHECK(items.backup == Id::load("id-1"));
  const auto changes = schemacpp::decode<Patch>(R"({"backup":null,"primary":"id-3"})");
  REQUIRE(changes);
  REQUIRE(schemacpp::apply_patch(items, *changes));
  CHECK_FALSE(items.backup);
  CHECK(items.primary.text() == "id-3");
  Patch bad{};
  schemacpp::set_field(bad.primary, Id::load("x"));
  const auto rejected = schemacpp::apply_patch(items, std::move(bad));
  REQUIRE_FALSE(rejected);
  expect_one_issue(rejected.error(), IssueKind::violated_constraint, "$.primary");
  CHECK(items.primary.text() == "id-3");
  const auto difference = schemacpp::diff(Directory{}, items);
  REQUIRE(difference.primary);
  CHECK(difference.primary->text() == "id-3");
}

} // namespace

namespace catalog_tools {
inline int calls{};

[[= schemacpp::tool{"Find a catalog item"}]] inline catalog::Id lookup(Item item) {
  ++calls;
  return item.id;
}

[[= schemacpp::tool{"Use the current item by default"}]] inline catalog::Id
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
[[= schemacpp::tool{"Needs a default"}]] void missing(catalog::Id id);
} // namespace invalid_adapters

template <> struct schemacpp::adapter<invalid_adapters::Aggregate> {};
template <> struct schemacpp::adapter<invalid_adapters::Domain<0>> {};

template <int N> struct schemacpp::adapter<invalid_adapters::Domain<N>> {
  using T = invalid_adapters::Domain<N>;
  using wire_type = std::conditional_t<N == 1, std::string_view,
                                       std::conditional_t<N == 2, std::vector<T>, int>>;
  static std::conditional_t<N == 3, T, schemacpp::Result<T>> from_wire(wire_type);
  static std::conditional_t<N == 4, int, schemacpp::Result<wire_type>>
  to_wire(const T&);
};

template <> struct schemacpp::adapter<invalid_adapters::Domain<5>> {
  using wire_type = std::optional<int>;
  static schemacpp::Result<invalid_adapters::Domain<5>> from_wire(wire_type);
  static schemacpp::Result<wire_type> to_wire(const invalid_adapters::Domain<5>&);
};

namespace {
using Nullable = invalid_adapters::Domain<5>;
struct[[= schemacpp::transparent]] Box {
  Nullable value;
};

static_assert(schemacpp::SupportedValue<Nullable>);
static_assert(!schemacpp::SupportedValue<std::optional<Nullable>>);
static_assert(!schemacpp::SupportedValue<std::optional<Box>>);
static_assert(!schemacpp::SupportedValue<std::optional<std::indirect<Nullable>>>);

TEST_CASE("adapter definitions fail concept checks with a targeted diagnostic") {
  using namespace invalid_adapters;
  static_assert(!schemacpp::SupportedValue<Aggregate>);
  static_assert(!schemacpp::SupportedValue<Domain<0>>);
  static_assert(!schemacpp::Encodable<Domain<1>>);
  static_assert(!schemacpp::SupportedValue<Domain<2>>);
  static_assert(!schemacpp::Decodable<Domain<3>>);
  static_assert(!schemacpp::Encodable<Domain<4>>);
  CHECK(schemacpp::supported_value_diagnostic<Aggregate>().contains("conflicts"));
  CHECK(schemacpp::supported_value_diagnostic<Domain<0>>().contains("wire_type"));
  CHECK(schemacpp::supported_value_diagnostic<Domain<1>>().contains("borrowed text"));
  CHECK(schemacpp::supported_value_diagnostic<Domain<2>>().contains(
      "has a cyclic schemacpp::adapter wire_type"));
  CHECK(schemacpp::supported_value_diagnostic<Domain<3>>().contains("from_wire"));
  CHECK(schemacpp::supported_value_diagnostic<Domain<4>>().contains("to_wire"));
  CHECK(schemacpp::tools_diagnostic<^^missing>().contains("default-constructible"));
}

TEST_CASE("adapted inputs and results use the same schema and stage as bound tools") {
  using schemacpp::ErrorStage;
  constexpr auto catalog = schemacpp::describe<^^catalog_tools>();
  static_assert(catalog[0].input_schema == schemacpp::input_schema_v<Item>);
  static_assert(catalog[0].output_schema == schemacpp::schema_v<Id>);
  const auto tools = schemacpp::bind<^^catalog_tools>();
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
  const auto view = schemacpp::JsonView::parse(R"({"id":"id-7"})").value();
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
  explicit Payload(schemacpp::Json raw) : value{std::move(raw)} {}
  schemacpp::Json value;
};
} // namespace

template <> struct schemacpp::adapter<Payload> {
  using wire_type = schemacpp::Json;
  static schemacpp::Result<Payload> from_wire(wire_type wire) {
    return Payload{std::move(wire)};
  }
  static schemacpp::Result<wire_type> to_wire(const Payload& payload) {
    return payload.value;
  }
};

TEST_CASE("the wire type controls canonical and verbatim spelling with an adapter") {
  constexpr auto input = R"({ "z":1, "a":2 })";
  auto payload = schemacpp::decode<Payload>(input);
  REQUIRE(payload);
  const auto canonical = schemacpp::encode(*payload);
  const auto verbatim = schemacpp::encode_verbatim(*payload);
  REQUIRE(canonical);
  REQUIRE(verbatim);
  CHECK(canonical->text == R"({"a":2,"z":1})");
  CHECK(verbatim->text == input);
  REQUIRE(schemacpp::encode_into(*payload, payload->value.text));
  CHECK(payload->value.text == std::string{input} + canonical->text);
}

namespace {

int counting_to_wire_calls = 0;

class CountingValue {
public:
  explicit CountingValue(int v) : value{v} {}
  int value;
};

} // namespace

template <> struct schemacpp::adapter<CountingValue> {
  using wire_type = int;
  static schemacpp::Result<CountingValue> from_wire(int wire) {
    return CountingValue{wire};
  }
  static schemacpp::Result<int> to_wire(const CountingValue& item) {
    ++counting_to_wire_calls;
    if (item.value < 0) {
      return schemacpp::fail("must be non-negative");
    }
    return item.value;
  }
};

TEST_CASE("encode_checked converts an adapted value once and *_into appends cleanly") {
  counting_to_wire_calls = 0;
  const auto encoded = schemacpp::encode_checked(CountingValue{42});
  REQUIRE(encoded);
  CHECK(encoded->text == "42");
  CHECK(counting_to_wire_calls == 1);

  std::string out{"prefix:"};
  REQUIRE(schemacpp::encode_checked_into(CountingValue{7}, out));
  CHECK(out == "prefix:7");
  CHECK(counting_to_wire_calls == 2);

  const auto bad = schemacpp::encode_checked_into(CountingValue{-1}, out);
  REQUIRE_FALSE(bad);
  CHECK(out == "prefix:7");
  CHECK(bad.error().message == "$ must be non-negative");

  std::string pretty{"p:"};
  REQUIRE(
      schemacpp::encode_pretty_into(Payload{schemacpp::Json{R"({"a":1})"}}, pretty));
  CHECK(pretty == "p:{\n  \"a\": 1\n}");
}
