// fields_v, field_members_v, declaration_order_v, enumerators_v,
// enumerator_named(), and enumerator_name(): what the codec and the schema
// already hold about an object's fields and an enum's enumerators, published
// for a program that describes a type in a form of its own. The tests state
// each view for every way a field gets its key, its required flag, its
// declaration order, and its schema, and prove that a field's schema is the
// text its object's schema holds under the key.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/codec.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <scrydantic/tools.hpp>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace field_metadata {

using scrydantic::FieldDescriptor;

// ---- The types ---------------------------------------------------------------

inline scrydantic::Status known_city(const std::string& city) {
  if (city == "Oslo" || city == "Lima") {
    return {};
  }
  return std::unexpected(
      scrydantic::rejection("must be a known city", "has no row in cities"));
}

// The guide's Booking: two required members and one with an initializer.
struct Booking {
  [[= scrydantic::check<&known_city>]] std::string city;
  [[= scrydantic::range{.min = 1, .max = 8}]] std::int32_t guests;
  [[= scrydantic::length{.max = 200}]] std::string note{};
};

// Another library's annotation, which Scrydantic does not read.
struct column {
  int index{};
};

// A renamed member stands where its key sorts, and members carry annotations
// that only the other library reads.
struct Row {
  [[= column{2}]] std::string title;
  [[ = column{1}, = scrydantic::name{"id"} ]] std::int64_t identifier{};
  std::optional<double> weight;
};

// Declared out of alphabetical order, which is the order the names are listed in.
enum class Sky { overcast, clear };

enum class Channel {
  stable,
  pre_release[[= scrydantic::name{"pre-release"}]],
  nightly,
};

enum class[[= scrydantic::rename_all{scrydantic::kebab_case}]] Mode {
  read_only,
  read_write[[= scrydantic::name{"rw"}]],
  append_only,
};

// skip_null on the class: an optional member may be left out, but for the one
// that emit_null takes back.
struct[[= scrydantic::skip_null]] Patch {
  std::optional<std::string> title;
  [[= scrydantic::emit_null]] std::optional<std::int32_t> priority;
  [[= scrydantic::description{"Row to change"}]] std::string id;
  std::int32_t revision{1};
};

// A class that contains itself: as a root it refers to itself as "#".
struct Category {
  std::string name;
  [[= scrydantic::description{"Narrower categories"}]] std::vector<Category> children;
};

// A class that holds a recursive one, which its schema defines under "$defs".
struct Shelf {
  [[= scrydantic::description{"Where it starts"}]] Category root;
  std::optional<Category> spare;
  std::string label;
};

struct Page {
  [[= scrydantic::description{"Opaque cursor"}]] std::optional<std::string> cursor;
  std::int32_t limit{50};
};

// The fields of a flattened member are fields of the object that holds it.
struct Listing {
  std::string query;
  [[= scrydantic::flatten]] Page page;
};

// Every keyword a member's schema can carry beside its type: a title, custom
// keywords, a constraint, and a default, under keys that a class rule spells.
struct[[= scrydantic::rename_all{scrydantic::camel_case}]] Event {
  [[
    = scrydantic::title{"Starts"},
    = scrydantic::keyword_string{"format", "date"}
  ]] std::string starts_on;
  [[
    = scrydantic::keyword{"uniqueItems", "true"}, = scrydantic::items{.max = 3}
  ]] std::vector<std::string>
      tag_names{};
  Sky sky{Sky::clear};
};

// Encoding alone accepts a std::string_view member, so the type has no schema.
struct Borrowed {
  std::string_view text;
  std::int32_t count{};
};

// A tagged alternative's tag is carried under "type", and is no member.
struct[[= scrydantic::tag{"circle"}]] Circle {
  double radius{};
};

// A function whose argument object is listed: an annotated parameter and one
// with a default argument.
inline std::string
plan([[= scrydantic::description{"City name"}]] std::string city,
     [[= scrydantic::range{.min = 1, .max = 14}]] std::int32_t days = 1) {
  return city + ":" + std::to_string(days);
}

using PlanArguments = scrydantic::arguments_t<^^plan>;

// A function without parameters has an argument object without fields.
inline std::int32_t ping() { return 1; }

using PingArguments = scrydantic::arguments_t<^^ping>;

// Declared out of alphabetical order, so declaration_order_v differs from keys_v.
struct Pair {
  int second;
  int first;
};

// C++ identifiers are alphabetical, while JSON keys flip their order.
struct RenamedPair {
  [[= scrydantic::name{"zeta"}]] int alpha;
  [[= scrydantic::name{"aardvark"}]] int beta;
};

// Nested flatten in the middle of a struct, alongside an empty flattened struct.
struct Empty {};

struct InnerFlat {
  int zeta;
  int alpha;
};

struct MiddleFlat {
  int omega;
  [[= scrydantic::flatten]] InnerFlat inner;
  [[= scrydantic::flatten]] Empty empty;
  int beta;
};

struct OuterFlat {
  int last;
  [[= scrydantic::flatten]] MiddleFlat middle;
  int first;
};

// A function whose parameters are declared out of alphabetical order.
inline std::string greet(std::string zebra, int apple) {
  return zebra + ":" + std::to_string(apple);
}

using GreetArguments = scrydantic::arguments_t<^^greet>;

// A function taking a lone aggregate parameter (with flattened members).
inline int sum_outer(OuterFlat input) {
  return input.last + input.middle.omega + input.middle.inner.zeta +
         input.middle.inner.alpha + input.middle.beta + input.first;
}

using SumOuterArguments = scrydantic::arguments_t<^^sum_outer>;

// Context and supplied parameter, omitted from the synthesized argument object.
struct Session {
  std::string user{};
  std::string token{};
};

struct Token {
  std::string value{};
};

} // namespace field_metadata

template <>
struct scrydantic::supplier<field_metadata::Token, field_metadata::Session> {
  static field_metadata::Token supply(const field_metadata::Session& session) {
    return {.value = session.token};
  }
};

namespace field_metadata {

inline std::string dispatch(const Session& session, std::string zebra, Token token,
                            int middle, std::string alpha = "a") {
  return session.user + ":" + zebra + ":" + token.value + ":" + std::to_string(middle) +
         ":" + alpha;
}

using DispatchArguments = scrydantic::arguments_t<^^dispatch, Session>;

// ---- Helpers -----------------------------------------------------------------

constexpr bool same(const FieldDescriptor& field, const FieldDescriptor& expected) {
  return field.key == expected.key && field.description == expected.description &&
         field.required == expected.required && field.schema == expected.schema;
}

template <typename Type>
constexpr bool fields_are(const std::vector<FieldDescriptor>& expected) {
  const auto& fields = scrydantic::fields_v<Type>;
  if (fields.size() != expected.size()) {
    return false;
  }
  for (std::size_t index = 0; index < fields.size(); ++index) {
    if (!same(fields[index], expected[index])) {
      return false;
    }
  }
  return true;
}

template <typename Enum>
constexpr bool names_are(const std::vector<std::string_view>& expected) {
  const auto& names = scrydantic::enumerators_v<Enum>;
  return std::vector<std::string_view>{names.begin(), names.end()} == expected;
}

// The `properties` and `required` members of an object's schema, written from
// fields_v alone. None of the keys here needs a JSON escape.
template <typename Type> std::string members_from_fields() {
  std::string properties{R"("properties":{)"};
  std::string required{R"("required":[)"};
  bool first_property = true;
  bool first_required = true;
  for (const FieldDescriptor& field : scrydantic::fields_v<Type>) {
    const std::string key = '"' + std::string{field.key} + '"';
    properties += (first_property ? "" : ",") + key + ':' + std::string{field.schema};
    first_property = false;
    if (field.required) {
      required += (first_required ? "" : ",") + key;
      first_required = false;
    }
  }
  return properties + "}," + required + "]";
}

// Whether the schema of `Type` holds exactly the fields that fields_v lists:
// each field's schema text under its key, in the same order, and the same
// required keys.
template <typename Type> bool schema_holds_fields(const std::string_view schema) {
  return schema.find(members_from_fields<Type>()) != std::string_view::npos;
}

// ---- fields_v ----------------------------------------------------------------

// The fields of the guide's Booking.
static_assert(fields_are<Booking>({
    {.key = "city",
     .description = "",
     .required = true,
     .schema = R"({"type":"string"})"},
    {.key = "guests",
     .description = "",
     .required = true,
     .schema = R"({"maximum":8,"minimum":1,"type":"integer"})"},
    {.key = "note",
     .description = "",
     .required = false,
     .schema = R"({"default":"","maxLength":200,"type":"string"})"},
}));

// A field is listed where keys_v lists its key, so a renamed member stands
// where its name sorts.
static_assert(scrydantic::keys_v<Row> ==
              std::array<std::string_view, 3>{"id", "title", "weight"});
static_assert(fields_are<Row>({
    {.key = "id",
     .description = "",
     .required = false,
     .schema = R"({"default":0,"type":"integer"})"},
    {.key = "title",
     .description = "",
     .required = true,
     .schema = R"({"type":"string"})"},
    {.key = "weight",
     .description = "",
     .required = true,
     .schema = R"({"anyOf":[{"type":"number"},{"type":"null"}]})"},
}));

// `required` is what the schema says: under skip_null an optional member is
// not, emit_null makes it required again, and an initializer makes any member
// optional.
static_assert(fields_are<Patch>({
    {.key = "id",
     .description = "Row to change",
     .required = true,
     .schema = R"({"description":"Row to change","type":"string"})"},
    {.key = "priority",
     .description = "",
     .required = true,
     .schema = R"({"anyOf":[{"type":"integer"},{"type":"null"}]})"},
    {.key = "revision",
     .description = "",
     .required = false,
     .schema = R"({"default":1,"type":"integer"})"},
    {.key = "title",
     .description = "",
     .required = false,
     .schema = R"({"anyOf":[{"type":"string"},{"type":"null"}]})"},
}));

// A member whose type contains its own class refers to the root of the schema
// that the fields belong to.
static_assert(fields_are<Category>({
    {.key = "children",
     .description = "Narrower categories",
     .required = true,
     .schema =
         R"({"description":"Narrower categories","items":{"$ref":"#"},"type":"array"})"},
    {.key = "name",
     .description = "",
     .required = true,
     .schema = R"({"type":"string"})"},
}));

// A member of a recursive class refers to that class's definition in the schema
// of the class that holds the member, with what the member states beside it.
static_assert(fields_are<Shelf>({
    {.key = "label",
     .description = "",
     .required = true,
     .schema = R"({"type":"string"})"},
    {.key = "root",
     .description = "Where it starts",
     .required = true,
     .schema =
         R"({"$ref":"#/$defs/field_metadata.Category","description":"Where it starts"})"},
    {.key = "spare",
     .description = "",
     .required = true,
     .schema =
         R"({"anyOf":[{"$ref":"#/$defs/field_metadata.Category"},{"type":"null"}]})"},
}));

// A flattened member's fields are listed among the object's own, and the
// member itself is not.
static_assert(fields_are<Listing>({
    {.key = "cursor",
     .description = "Opaque cursor",
     .required = true,
     .schema =
         R"({"anyOf":[{"type":"string"},{"type":"null"}],"description":"Opaque cursor"})"},
    {.key = "limit",
     .description = "",
     .required = false,
     .schema = R"({"default":50,"type":"integer"})"},
    {.key = "query",
     .description = "",
     .required = true,
     .schema = R"({"type":"string"})"},
}));

// A title, custom keywords, a constraint, and a default are all in the text,
// under the key the class's rule spells.
static_assert(fields_are<Event>({
    {.key = "sky",
     .description = "",
     .required = false,
     .schema = R"({"default":"clear","enum":["overcast","clear"],"type":"string"})"},
    {.key = "startsOn",
     .description = "",
     .required = true,
     .schema = R"({"format":"date","title":"Starts","type":"string"})"},
    {.key = "tagNames",
     .description = "",
     .required = false,
     .schema =
         R"({"default":[],"items":{"type":"string"},"maxItems":3,"type":"array","uniqueItems":true})"},
}));

using EventUpdate = scrydantic::patch_t<Event>;
static_assert(scrydantic::keys_v<EventUpdate> == scrydantic::keys_v<Event>);
static_assert(scrydantic::fields_v<EventUpdate>[1].schema ==
              R"({"format":"date","title":"Starts","type":"string"})");
static_assert(
    scrydantic::fields_v<EventUpdate>[2].schema ==
    R"({"items":{"type":"string"},"maxItems":3,"type":"array","uniqueItems":true})");

// The outer optional alone controls key presence, even for nullable members.
struct NullPolicy {
  [[= scrydantic::skip_null]] std::optional<int> a;
  [[= scrydantic::emit_null]] std::optional<int> b;
};
using NullUpdate = scrydantic::patch_t<NullPolicy>;
static_assert(std::meta::annotations_of_with_type(^^NullUpdate::a,
                                                  ^^scrydantic::skip_null_t)
                  .empty());
static_assert(std::meta::annotations_of_with_type(^^NullUpdate::b,
                                                  ^^scrydantic::emit_null_t)
                  .empty());

// The argument object of a function: a parameter's description, and a
// parameter with a default argument, which is not required and whose schema is
// that of the parameter's own type.
static_assert(fields_are<PlanArguments>({
    {.key = "city",
     .description = "City name",
     .required = true,
     .schema = R"({"description":"City name","type":"string"})"},
    {.key = "days",
     .description = "",
     .required = false,
     .schema = R"({"maximum":14,"minimum":1,"type":"integer"})"},
}));

// A type that only encoding accepts has fields and no schema.
static_assert(!scrydantic::SupportedValue<Borrowed>);
static_assert(fields_are<Borrowed>({
    {.key = "count", .description = "", .required = false, .schema = ""},
    {.key = "text", .description = "", .required = true, .schema = ""},
}));

// A tag is not a field, an empty class has none, and the type may be qualified.
static_assert(fields_are<Circle>({
    {.key = "radius",
     .description = "",
     .required = false,
     .schema = R"({"default":0,"type":"number"})"},
}));
static_assert(scrydantic::fields_v<std::monostate>.empty());
static_assert(fields_are<const Page&>({
    {.key = "cursor",
     .description = "Opaque cursor",
     .required = true,
     .schema =
         R"({"anyOf":[{"type":"string"},{"type":"null"}],"description":"Opaque cursor"})"},
    {.key = "limit",
     .description = "",
     .required = false,
     .schema = R"({"default":50,"type":"integer"})"},
}));

// The list is an array of the type the header names, one field for each key.
static_assert(std::same_as<decltype(scrydantic::fields_v<Booking>),
                           const std::array<FieldDescriptor, 3>>);

template <typename Type>
constexpr bool keys_match = [] {
  const auto& fields = scrydantic::fields_v<Type>;
  const auto& keys = scrydantic::keys_v<Type>;
  if (fields.size() != keys.size()) {
    return false;
  }
  for (std::size_t index = 0; index < fields.size(); ++index) {
    if (fields[index].key != keys[index]) {
      return false;
    }
  }
  return true;
}();

static_assert(keys_match<Booking> && keys_match<Row> && keys_match<Patch> &&
              keys_match<Category> && keys_match<Shelf> && keys_match<Listing> &&
              keys_match<Event> && keys_match<Borrowed> && keys_match<PlanArguments>);

// Each field is a constant, so `template for` can visit the list as well.
template <typename Type> consteval std::size_t required_count() {
  std::size_t count = 0;
  template for (constexpr FieldDescriptor field : scrydantic::fields_v<Type>) {
    count += field.required ? 1 : 0;
  }
  return count;
}

static_assert(required_count<Booking>() == 2 && required_count<Patch>() == 2 &&
              required_count<PingArguments>() == 0);

// ---- field_members_v ---------------------------------------------------------

// The member behind each field, in the order of the keys, whatever the key is.
static_assert(scrydantic::field_members_v<Row> ==
              std::array{^^Row::identifier, ^^Row::title, ^^Row::weight});

// A flattened class's member is the one that declares the field.
static_assert(scrydantic::field_members_v<Listing> ==
              std::array{^^Page::cursor, ^^Page::limit, ^^Listing::query});

// In an argument object the member of a parameter with a default argument is an
// optional of the parameter's type, and it carries the parameter's annotations.
static_assert(std::meta::type_of(scrydantic::field_members_v<PlanArguments>[0]) ==
              std::meta::dealias(^^std::string));
static_assert(std::meta::type_of(scrydantic::field_members_v<PlanArguments>[1]) ==
              ^^std::optional<std::int32_t>);
static_assert(std::meta::annotations_of_with_type(
                  scrydantic::field_members_v<PlanArguments>[1], ^^scrydantic::range)
                  .size() == 1);

// A class without members has an empty list of each kind, which can be visited.
static_assert(scrydantic::fields_v<PingArguments>.empty());
static_assert(scrydantic::field_members_v<PingArguments>.empty());
static_assert(scrydantic::field_members_v<std::monostate>.empty());
static_assert(scrydantic::field_members_v<const Row&> ==
              scrydantic::field_members_v<Row>);

// The other library's own reading of a member: the column it is stored in, or
// -1 for a member without one.
consteval int column_of(const std::meta::info member) {
  const auto columns = std::meta::annotations_of_with_type(member, ^^column);
  return columns.empty() ? -1 : std::meta::extract<column>(columns.front()).index;
}

// One cell of a table header for each field: its key and its column, and, from
// the member's own type, whether the cell holds a number. `template for` visits
// the members at compile time, so each iteration splices its member's type.
template <typename Type> std::vector<std::string> header() {
  std::vector<std::string> cells{};
  // Unused for a class without members, whose expansion is empty.
  [[maybe_unused]] std::size_t index = 0;
  template for (constexpr std::meta::info member : scrydantic::field_members_v<Type>) {
    using Member = typename[:std::meta::type_of(member):];
    constexpr int at = column_of(member);
    cells.push_back(std::string{scrydantic::fields_v<Type>[index].key} + "@" +
                    std::to_string(at) +
                    (std::is_arithmetic_v<Member> ? " number" : " text"));
    ++index;
  }
  return cells;
}

constexpr auto empty_keys(const auto& row) {
  std::vector<std::string_view> empty{};
  scrydantic::for_each_field(row, [&](const FieldDescriptor& field, auto& value) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(value)>>);
    if (value == std::remove_cvref_t<decltype(value)>{}) {
      empty.push_back(field.key);
    }
  });
  return empty;
}

// ---- declaration_order_v -----------------------------------------------------

template <typename Type>
constexpr std::vector<std::string_view> keys_in_declaration_order() {
  std::vector<std::string_view> result{};
  for (const std::size_t index : scrydantic::declaration_order_v<Type>) {
    result.push_back(scrydantic::keys_v<Type>[index]);
  }
  return result;
}

template <typename Type>
consteval std::vector<std::meta::info> members_in_declaration_order() {
  std::vector<std::meta::info> result{};
  template for (constexpr std::size_t index : scrydantic::declaration_order_v<Type>) {
    result.push_back(scrydantic::field_members_v<Type>[index]);
  }
  return result;
}

template <typename Type> std::vector<std::string> header_in_declaration_order() {
  std::vector<std::string> cells{};
  template for (constexpr std::size_t index : scrydantic::declaration_order_v<Type>) {
    constexpr std::meta::info member = scrydantic::field_members_v<Type>[index];
    using Member = typename[:std::meta::type_of(member):];
    constexpr int at = column_of(member);
    cells.push_back(std::string{scrydantic::fields_v<Type>[index].key} + "@" +
                    std::to_string(at) +
                    (std::is_arithmetic_v<Member> ? " number" : " text"));
  }
  return cells;
}

// Pair: declaration order is second, first while keys_v stays first, second.
static_assert(scrydantic::keys_v<Pair> ==
              std::array<std::string_view, 2>{"first", "second"});
static_assert(scrydantic::declaration_order_v<Pair> ==
              std::array<std::size_t, 2>{1, 0});
static_assert(keys_in_declaration_order<Pair>() ==
              std::vector<std::string_view>{"second", "first"});
static_assert(std::same_as<decltype(scrydantic::declaration_order_v<Pair>),
                           const std::array<std::size_t, 2>>);

// Const and reference qualifiers are stripped.
static_assert(scrydantic::declaration_order_v<const Pair&> ==
              scrydantic::declaration_order_v<Pair>);
static_assert(scrydantic::declaration_order_v<const Row&> ==
              scrydantic::declaration_order_v<Row>);

// Renamed members (name and rename_all): keys_v sorts by JSON key while
// declaration_order_v follows C++ declaration order (including non-involutions).
static_assert(scrydantic::keys_v<RenamedPair> ==
              std::array<std::string_view, 2>{"aardvark", "zeta"});
static_assert(scrydantic::declaration_order_v<RenamedPair> ==
              std::array<std::size_t, 2>{1, 0});
static_assert(keys_in_declaration_order<RenamedPair>() ==
              std::vector<std::string_view>{"zeta", "aardvark"});

static_assert(scrydantic::declaration_order_v<Row> ==
              std::array<std::size_t, 3>{1, 0, 2});
static_assert(keys_in_declaration_order<Row>() ==
              std::vector<std::string_view>{"title", "id", "weight"});

static_assert(scrydantic::declaration_order_v<Patch> ==
              std::array<std::size_t, 4>{3, 1, 0, 2});
static_assert(keys_in_declaration_order<Patch>() ==
              std::vector<std::string_view>{"title", "priority", "id", "revision"});

static_assert(scrydantic::declaration_order_v<Event> ==
              std::array<std::size_t, 3>{1, 2, 0});
static_assert(keys_in_declaration_order<Event>() ==
              std::vector<std::string_view>{"startsOn", "tagNames", "sky"});

// Flattened members expand in place, recursively, in their own declaration order;
// an empty flattened struct contributes nothing.
static_assert(scrydantic::declaration_order_v<Listing> ==
              std::array<std::size_t, 3>{2, 0, 1});
static_assert(keys_in_declaration_order<Listing>() ==
              std::vector<std::string_view>{"query", "cursor", "limit"});

static_assert(scrydantic::keys_v<OuterFlat> ==
              std::array<std::string_view, 6>{"alpha", "beta", "first", "last", "omega",
                                              "zeta"});
static_assert(scrydantic::declaration_order_v<OuterFlat> ==
              std::array<std::size_t, 6>{3, 4, 5, 0, 1, 2});
static_assert(keys_in_declaration_order<OuterFlat>() ==
              std::vector<std::string_view>{"last", "omega", "zeta", "alpha", "beta",
                                            "first"});
static_assert(members_in_declaration_order<OuterFlat>() ==
              std::vector<std::meta::info>{^^OuterFlat::last, ^^MiddleFlat::omega,
                                           ^^InnerFlat::zeta, ^^InnerFlat::alpha,
                                           ^^MiddleFlat::beta, ^^OuterFlat::first});

// Functions: synthesized argument objects follow declared parameter order
// (skipping context and supplied parameters), lone aggregate parameters follow
// the aggregate's declaration order, and zero-parameter functions are empty.
static_assert(scrydantic::keys_v<GreetArguments> ==
              std::array<std::string_view, 2>{"apple", "zebra"});
static_assert(scrydantic::declaration_order_v<GreetArguments> ==
              std::array<std::size_t, 2>{1, 0});
static_assert(keys_in_declaration_order<GreetArguments>() ==
              std::vector<std::string_view>{"zebra", "apple"});

static_assert(scrydantic::keys_v<DispatchArguments> ==
              std::array<std::string_view, 3>{"alpha", "middle", "zebra"});
static_assert(scrydantic::declaration_order_v<DispatchArguments> ==
              std::array<std::size_t, 3>{2, 1, 0});
static_assert(keys_in_declaration_order<DispatchArguments>() ==
              std::vector<std::string_view>{"zebra", "middle", "alpha"});

static_assert(scrydantic::declaration_order_v<SumOuterArguments> ==
              scrydantic::declaration_order_v<OuterFlat>);
static_assert(keys_in_declaration_order<SumOuterArguments>() ==
              std::vector<std::string_view>{"last", "omega", "zeta", "alpha", "beta",
                                            "first"});

static_assert(scrydantic::declaration_order_v<PingArguments>.empty());

// Empty structs produce an empty array that template for visits cleanly.
static_assert(scrydantic::declaration_order_v<Empty>.empty());
static_assert(scrydantic::declaration_order_v<std::monostate>.empty());
static_assert(std::same_as<decltype(scrydantic::declaration_order_v<Empty>),
                           const std::array<std::size_t, 0>>);
static_assert(members_in_declaration_order<Empty>().empty());

// ---- enumerators_v, enumerator_named(), and enumerator_name() ----------------

// Identifiers, in declaration order.
static_assert(names_are<Sky>({"overcast", "clear"}));
// A name annotation is the string in place of the identifier.
static_assert(names_are<Channel>({"stable", "pre-release", "nightly"}));
// A rule on the enum spells the identifiers, and a name annotation is as written.
static_assert(names_are<Mode>({"read-only", "rw", "append-only"}));
static_assert(names_are<const Sky&>({"overcast", "clear"}));
static_assert(std::same_as<decltype(scrydantic::enumerators_v<Sky>),
                           const std::array<std::string_view, 2>>);

template <typename Enum> constexpr bool round_trips_all_names() {
  for (const std::string_view name : scrydantic::enumerators_v<Enum>) {
    const auto enumerator = scrydantic::enumerator_named<Enum>(name);
    if (!enumerator || scrydantic::enumerator_name(*enumerator) != name) {
      return false;
    }
  }
  return true;
}

static_assert(round_trips_all_names<Sky>());
static_assert(round_trips_all_names<Channel>());
static_assert(round_trips_all_names<Mode>());

static_assert(scrydantic::enumerator_named<Mode>("read-only") == Mode::read_only);
static_assert(scrydantic::enumerator_named<Mode>("rw") == Mode::read_write);
static_assert(scrydantic::enumerator_named<Mode>("append-only") == Mode::append_only);
static_assert(scrydantic::enumerator_name(Mode::read_only) == "read-only");
static_assert(scrydantic::enumerator_name(Mode::read_write) == "rw");
static_assert(scrydantic::enumerator_name(Mode::append_only) == "append-only");

// Exact case-sensitive matching: renamed identifiers, empty, unlisted, and
// case-only mismatches all return empty.
static_assert(!scrydantic::enumerator_named<Mode>("read_only").has_value());
static_assert(!scrydantic::enumerator_named<Mode>("read_write").has_value());
static_assert(!scrydantic::enumerator_named<Mode>("READ-ONLY").has_value());
static_assert(!scrydantic::enumerator_named<Mode>("Rw").has_value());
static_assert(!scrydantic::enumerator_named<Mode>("").has_value());
static_assert(!scrydantic::enumerator_named<Mode>("unknown").has_value());
static_assert(!scrydantic::enumerator_named<Sky>("Clear").has_value());
static_assert(!scrydantic::enumerator_named<Channel>("pre_release").has_value());

// Undeclared values produce an empty view.
static_assert(scrydantic::enumerator_name(static_cast<Mode>(999)).empty());
static_assert(scrydantic::enumerator_name(static_cast<Sky>(-1)).empty());

// Cv- and reference-qualified Enum arguments work cleanly.
static_assert(std::same_as<decltype(scrydantic::enumerator_named<const Mode>("rw")),
                           std::optional<Mode>>);
static_assert(std::same_as<decltype(scrydantic::enumerator_named<const Mode&>("rw")),
                           std::optional<Mode>>);
static_assert(scrydantic::enumerator_named<const Mode>("rw") == Mode::read_write);
static_assert(scrydantic::enumerator_named<const Mode&>("append-only") ==
              Mode::append_only);
constexpr Mode const_mode = Mode::read_write;
static_assert(scrydantic::enumerator_name(const_mode) == "rw");
static_assert(scrydantic::enumerator_name<const Mode>(const_mode) == "rw");
static_assert(scrydantic::enumerator_name<const Mode&>(const_mode) == "rw");

static_assert(noexcept(scrydantic::enumerator_named<Mode>("rw")));
static_assert(noexcept(scrydantic::enumerator_name(Mode::read_write)));

// ---- At run time -------------------------------------------------------------

TEST_CASE("a field's schema is the text its object's schema holds under the key") {
  CHECK(schema_holds_fields<Booking>(scrydantic::schema_v<Booking>));
  CHECK(schema_holds_fields<Row>(scrydantic::schema_v<Row>));
  CHECK(schema_holds_fields<Patch>(scrydantic::schema_v<Patch>));
  CHECK(schema_holds_fields<Listing>(scrydantic::schema_v<Listing>));
  CHECK(schema_holds_fields<Event>(scrydantic::schema_v<Event>));
  CHECK(schema_holds_fields<Circle>(scrydantic::schema_v<Circle>));
  // A recursive root's references are to "#", and a holder's to its "$defs".
  CHECK(schema_holds_fields<Category>(scrydantic::schema_v<Category>));
  CHECK(schema_holds_fields<Shelf>(scrydantic::schema_v<Shelf>));
  // An argument object's schema is the function's input schema.
  CHECK(schema_holds_fields<PlanArguments>(scrydantic::input_schema_v<PlanArguments>));

  // The check tells one object's fields from another's.
  CHECK_FALSE(schema_holds_fields<Booking>(scrydantic::schema_v<Row>));
  CHECK(members_from_fields<Booking>() ==
        R"("properties":{"city":{"type":"string"},)"
        R"("guests":{"maximum":8,"minimum":1,"type":"integer"},)"
        R"("note":{"default":"","maxLength":200,"type":"string"}},)"
        R"("required":["city","guests"])");
}

TEST_CASE("fields_v lists what a value's JSON holds, in the order it is written") {
  const Booking booking{.city = "Oslo", .guests = 2, .note = "late"};
  const auto json = scrydantic::encode(booking);
  REQUIRE(json);
  const auto view = scrydantic::JsonView::parse(json->text);
  REQUIRE(view);
  const auto& fields = scrydantic::fields_v<Booking>;
  REQUIRE(view->size() == fields.size());
  for (std::size_t index = 0; index < fields.size(); ++index) {
    CHECK(view->key_at(index) == fields[index].key);
  }

  // A document that leaves out exactly the fields that are not required decodes.
  CHECK(scrydantic::decode<Booking>(R"({"city":"Oslo","guests":2})"));
  CHECK_FALSE(scrydantic::decode<Booking>(R"({"city":"Oslo","note":"late"})"));
}

// The listing in the guide's "Working with raw JSON".
TEST_CASE("the guide's listing of a Booking's fields") {
  std::ostringstream out{};
  for (const scrydantic::FieldDescriptor& field : scrydantic::fields_v<Booking>) {
    out << field.key << (field.required ? " (required) " : " ") << field.schema << '\n';
  }
  CHECK(out.str() == "city (required) {\"type\":\"string\"}\n"
                     "guests (required) {\"maximum\":8,\"minimum\":1,"
                     "\"type\":\"integer\"}\n"
                     "note {\"default\":\"\",\"maxLength\":200,\"type\":\"string\"}\n");
}

TEST_CASE("a function's parameters are listed from its argument object") {
  std::string usage{};
  for (const FieldDescriptor& field : scrydantic::fields_v<PlanArguments>) {
    usage += field.required ? " <" : " [";
    usage += field.key;
    usage += field.required ? ">" : "]";
    if (!field.description.empty()) {
      usage += " (";
      usage += field.description;
      usage += ")";
    }
  }
  CHECK(usage == " <city> (City name) [days]");

  // The flags say what a call may leave out.
  auto arguments = scrydantic::decode<PlanArguments>(R"({"city":"Oslo"})");
  REQUIRE(arguments);
  using scrydantic::validate;
  CHECK(validate(*arguments));
  CHECK(scrydantic::apply<^^plan>(std::move(*arguments)) == "Oslo:1");
  CHECK_FALSE(scrydantic::decode<PlanArguments>(R"({"days":3})"));
}

TEST_CASE("field_members_v gives each field's member to a library's own code") {
  CHECK(header<Row>() ==
        std::vector<std::string>{"id@1 number", "title@2 text", "weight@-1 text"});
  CHECK(header<Listing>() ==
        std::vector<std::string>{"cursor@-1 text", "limit@-1 number", "query@-1 text"});
  CHECK(header<PingArguments>().empty());
}

TEST_CASE("for_each_field visits the original members in declaration order") {
  static_assert(empty_keys(Empty{}).empty());
  static_assert(empty_keys(RenamedPair{}) ==
                std::vector<std::string_view>{"zeta", "aardvark"});
  CHECK(empty_keys(Row{.title = "a", .identifier = 0, .weight = {}}) ==
        std::vector<std::string_view>{"id", "weight"});
  CHECK(empty_keys(Patch{}) ==
        std::vector<std::string_view>{"title", "priority", "id"});
  OuterFlat row{};
  std::vector<const int*> addresses{};
  scrydantic::for_each_field<const OuterFlat>(
      row, [&](const FieldDescriptor&, auto& value) { addresses.push_back(&value); });
  CHECK(addresses ==
        std::vector<const int*>{&row.last, &row.middle.omega, &row.middle.inner.zeta,
                                &row.middle.inner.alpha, &row.middle.beta, &row.first});
}

constexpr auto visited_keys(const auto& object) {
  std::vector<std::string_view> keys{};
  scrydantic::for_each_key_value(object, [&](std::string_view key, auto& value) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(value)>>);
    keys.push_back(key);
  });
  return keys;
}

TEST_CASE("key-value visits follow the same layout without requesting descriptors") {
  static_assert(visited_keys(Empty{}).empty());
  static_assert(visited_keys(RenamedPair{}) ==
                keys_in_declaration_order<RenamedPair>());
  static_assert(visited_keys(Event{}) == keys_in_declaration_order<Event>());
  static_assert(visited_keys(Patch{}) == keys_in_declaration_order<Patch>());
  static_assert(visited_keys(Borrowed{}) == keys_in_declaration_order<Borrowed>());

  const OuterFlat row{};
  CHECK(visited_keys(row) == keys_in_declaration_order<OuterFlat>());
  std::vector<const int*> addresses{};
  scrydantic::for_each_key_value(
      row, [&](std::string_view, auto& value) { addresses.push_back(&value); });
  CHECK(addresses ==
        std::vector<const int*>{&row.last, &row.middle.omega, &row.middle.inner.zeta,
                                &row.middle.inner.alpha, &row.middle.beta, &row.first});

  struct Nested {
    Borrowed child;
  };
  const Nested nested{.child = {.text = "Oslo"}};
  scrydantic::for_each_key_value(nested, [&](std::string_view key, auto& value) {
    static_assert(std::same_as<decltype(value), const Borrowed&>);
    CHECK(key == "child");
    CHECK(&value == &nested.child);
  });
}

struct Address {
  [[ = scrydantic::name{"homeCity"},
     = scrydantic::check<&known_city> ]] std::string city;
  [[= scrydantic::skip_null]] std::optional<std::string> label;
};

struct Contact {
  [[= scrydantic::flatten]] Address address;
};

struct Profile {
  const int id{1};
  [[= scrydantic::flatten]] Contact contact;
};

TEST_CASE("key-value edits reach renamed fields through nested flattened owners") {
  static_assert([] {
    OuterFlat row{};
    int position = 0;
    scrydantic::for_each_key_value(
        row, [&](std::string_view, int& value) { value = ++position; });
    return row.middle.inner.zeta == 3 && row.first == 6;
  }());

  Profile profile{.contact = {.address = {.city = " Oslo ", .label = {}}}};
  auto& address = profile.contact.address;
  std::vector<std::string_view> keys{};
  scrydantic::for_each_key_value(profile, [&](std::string_view key, auto& value) {
    keys.push_back(key);
    using Reference = decltype(value);
    if constexpr (std::same_as<Reference, std::string&>) {
      CHECK(&value == &address.city);
      value.erase(value.find_last_not_of(' ') + 1);
      value.erase(0, value.find_first_not_of(' '));
    } else if constexpr (std::same_as<Reference, std::optional<std::string>&>) {
      CHECK(&value == &address.label);
      CHECK_FALSE(value);
      value = "home";
    } else {
      static_assert(std::same_as<Reference, const int&>);
      CHECK(&value == &profile.id);
    }
  });
  CHECK(keys == std::vector<std::string_view>{"id", "homeCity", "label"});
  CHECK(address.city == "Oslo");
  CHECK(address.label == "home");
  CHECK(scrydantic::validate(profile));
  scrydantic::for_each_key_value(profile, [](std::string_view, auto& value) {
    if constexpr (std::same_as<decltype(value), std::string&>) {
      value = "Unknown";
    }
  });
  CHECK_FALSE(scrydantic::validate(profile));
}

TEST_CASE("read-only visits keep mutable and reference members const") {
  struct References {
    int& external;
    mutable int cache{};
  };
  struct Envelope {
    [[= scrydantic::flatten]] References& refs;
  };
  int external = 1;
  References refs{external};
  Envelope envelope{refs};
  const auto read = [](const auto&, auto& value) {
    static_assert(std::same_as<decltype(value), const int&>);
  };
  scrydantic::for_each_key_value(std::as_const(envelope), read);
  scrydantic::for_each_field(envelope, read);
}

TEST_CASE("declaration_order_v visits fields and members in declaration order") {
  CHECK(header_in_declaration_order<Row>() ==
        std::vector<std::string>{"title@2 text", "id@1 number", "weight@-1 text"});
  CHECK(header_in_declaration_order<Listing>() ==
        std::vector<std::string>{"query@-1 text", "cursor@-1 text", "limit@-1 number"});
  CHECK(header_in_declaration_order<Empty>().empty());
  CHECK(header_in_declaration_order<PingArguments>().empty());

  // Runtime iteration over a function's argument object prints parameters in
  // parameter order, even when keys_v sorts them alphabetically.
  std::string usage{};
  for (const std::size_t index : scrydantic::declaration_order_v<DispatchArguments>) {
    const FieldDescriptor& field = scrydantic::fields_v<DispatchArguments>[index];
    usage += field.required ? " <" : " [";
    usage += field.key;
    usage += field.required ? ">" : "]";
  }
  CHECK(usage == " <zebra> <middle> [alpha]");

  const Session session{.user = "ada", .token = "tok"};
  auto arguments =
      scrydantic::decode<DispatchArguments>(R"({"zebra":"z","middle":42})");
  REQUIRE(arguments);
  CHECK(scrydantic::apply<^^dispatch, Session>(session, std::move(*arguments)) ==
        "ada:z:tok:42:a");
}

TEST_CASE("enumerators_v lists the strings that the codec reads and writes") {
  constexpr std::array modes{Mode::read_only, Mode::read_write, Mode::append_only};
  const auto& names = scrydantic::enumerators_v<Mode>;
  REQUIRE(names.size() == modes.size());
  for (std::size_t index = 0; index < names.size(); ++index) {
    const std::string text = '"' + std::string{names[index]} + '"';
    const auto encoded = scrydantic::encode(modes[index]);
    REQUIRE(encoded);
    CHECK(encoded->text == text);
    const auto decoded = scrydantic::decode<Mode>(text);
    REQUIRE(decoded);
    CHECK(*decoded == modes[index]);
  }
  CHECK(scrydantic::schema_v<Mode> ==
        R"({"enum":["read-only","rw","append-only"],"type":"string"})");
}

TEST_CASE("enumerator_named and enumerator_name match encode and decode at run time") {
  const std::array modes{Mode::read_only, Mode::read_write, Mode::append_only};
  const auto& names = scrydantic::enumerators_v<Mode>;
  REQUIRE(names.size() == modes.size());
  for (std::size_t index = 0; index < names.size(); ++index) {
    const std::string runtime_name{names[index]};
    const auto found = scrydantic::enumerator_named<Mode>(runtime_name);
    REQUIRE(found);
    CHECK(*found == modes[index]);

    const std::string_view returned = scrydantic::enumerator_name(modes[index]);
    CHECK(returned == names[index]);
    // Returned views point into static storage, matching enumerators_v.
    CHECK(returned.data() == names[index].data());

    // Round-trip agreement with encode() (without surrounding quotes) and decode().
    const auto encoded = scrydantic::encode(modes[index]);
    REQUIRE(encoded);
    CHECK(encoded->text == '"' + std::string{returned} + '"');
    const auto decoded = scrydantic::decode<Mode>(*encoded);
    REQUIRE(decoded);
    CHECK(*decoded == *found);
  }

  // Const-qualified Enum and const lvalue arguments.
  const Mode value = Mode::read_write;
  CHECK(scrydantic::enumerator_named<const Mode>(std::string{"rw"}) ==
        Mode::read_write);
  CHECK(scrydantic::enumerator_name(value) == "rw");
  CHECK(scrydantic::enumerator_name<const Mode>(value) == "rw");

  // Unlisted, empty, identifier-only, and case-differing names return nullopt.
  for (const std::string bad :
       {"", "read_only", "read_write", "READ-ONLY", "Rw", "append_only", "unknown"}) {
    CHECK_FALSE(scrydantic::enumerator_named<Mode>(bad).has_value());
  }

  // Undeclared enumerator values return an empty view.
  const auto undeclared = static_cast<Mode>(999);
  CHECK(scrydantic::enumerator_name(undeclared).empty());
  CHECK(scrydantic::enumerator_name(static_cast<Sky>(-1)).empty());
}

} // namespace field_metadata
