// validate(): a value the program built is checked against the constraints and
// validators of its type, and reported as decoding its JSON would report it.
// Each constraint kind, member and class validators and the order they run in,
// every shape the walk goes through, the cap on issues, what is left to
// encode(), and the types that are known valid at compile time.

#include "test_helpers.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace {

using schemacpp::check;
using schemacpp::flatten;
using schemacpp::IssueKind;
using schemacpp::items;
using schemacpp::length;
using schemacpp::multiple_of;
using schemacpp::pattern;
using schemacpp::range;
using schemacpp::Status;
using schemacpp::validate;

// ---- Constrained types -------------------------------------------------------

// The issue's example.
struct Ranged {
  [[= range{.min = 0, .max = 10}]] int v;
};

struct Ages {
  [[= range{.min = 0, .max = 150}]] std::int32_t inclusive{};
  [[= range{.exclusive_min = 0, .exclusive_max = 10}]] std::int64_t exclusive{1};
  [[= range{.min = 1}]] std::uint32_t at_least{1};
};

struct Shares {
  [[= range{.exclusive_min = 0.0, .max = 1}]] double share{0.5};
  [[= range{.exclusive_max = 2.5f}]] float below{};
  [[= range{.min = 0.0}]] double positive{};
};

struct Steps {
  [[= multiple_of{5}]] std::int32_t five{};
  [[= multiple_of{0.25}]] double quarter{};
  [[= multiple_of{0.75f}]] float step{};
  [[ = range{.max = 20}, = multiple_of{3} ]] std::uint16_t both{};
};

struct Texts {
  [[= length{.min = 1, .max = 3}]] std::string short_name{"a"};
  [[= pattern{R"(^\d+$)"}]] std::string digits;
};

struct Lists {
  [[= items{.min = 1, .max = 2}]] std::vector<std::int32_t> pair{1};
};

struct Row {
  [[= range{.min = 0}]] std::int32_t age{};
};

struct Many {
  std::vector<Row> rows;
};

// A renamed member is reported under its wire name.
struct Budget {
  [[ = schemacpp::name{"max_tokens"},
     = range{.min = 1, .max = 4096} ]] std::uint32_t limit{1};
};

// A default outside its own constraint, which decoding never checks.
struct Counter {
  [[= range{.min = 1}]] std::int32_t count = 0;
};

// ---- Validators --------------------------------------------------------------

// How many times each counting validator has run.
struct Calls {
  std::size_t nonempty{};
  std::size_t capitalized{};
  std::size_t ordered{};
  std::size_t window{};
  std::size_t never{};
};

Calls calls{};

[[nodiscard]] Status reject(std::string model_message, std::string host_message = {}) {
  return std::unexpected(
      schemacpp::rejection(std::move(model_message), std::move(host_message)));
}

Status is_known_city(const std::string& city) {
  return city == "Oslo" || city == "Lima"
             ? Status{}
             : reject("must be a known city",
                      "names " + city + ", which the gazetteer lacks");
}

Status is_nonempty(const std::string& text) {
  ++calls.nonempty;
  return text.empty() ? reject("must not be empty") : Status{};
}

// Relies on is_nonempty, which runs first: front() of an empty string is
// undefined, so this one must never see one.
Status is_capitalized(const std::string& text) {
  ++calls.capitalized;
  return text.front() >= 'A' && text.front() <= 'Z' ? Status{}
                                                    : reject("must be capitalized");
}

Status is_even(const std::int32_t& value) noexcept {
  return value % 2 == 0 ? Status{} : reject("must be even");
}

Status is_never(const std::int32_t& /*value*/) {
  ++calls.never;
  return reject("is never valid");
}

struct Trip {
  [[= check<&is_known_city>]] std::string from{"Oslo"};
  [[ = length{.max = 4}, = check<&is_known_city> ]] std::string to{"Lima"};
  [[= check<&is_even>]] std::optional<std::int32_t> passengers;
};

struct Title {
  [[ = length{.max = 16}, = check<&is_nonempty>,
     = check<&is_capitalized> ]] std::string text;
};

struct Interval;
Status is_ordered(const Interval& interval);

struct[[= check<&is_ordered>]] Interval {
  [[= range{.min = 0}]] std::int32_t low{};
  std::int32_t high{};
};

Status is_ordered(const Interval& interval) {
  ++calls.ordered;
  return interval.low <= interval.high ? Status{}
                                       : reject("must have low at most high");
}

// ---- Shapes ------------------------------------------------------------------

struct[[= schemacpp::tag{"circle"}]] Disc {
  [[= range{.exclusive_min = 0.0}]] double radius{1.0};
};

struct[[= schemacpp::tag{"label"}]] Label {
  [[= length{.min = 1}]] std::string text{"x"};
};

struct[[= schemacpp::tag{"gap"}]] Gap {
  std::int32_t width{};
};

using Mark = std::variant<Disc, Label, Gap>;

struct Nested {
  Row row;
  std::optional<Row> maybe;
  std::vector<Row> rows;
  std::array<Row, 2> pair;
  std::indirect<Row> boxed;
  std::optional<std::indirect<Row>> maybe_boxed;
  std::map<std::string, Row> by_name;
  Mark mark;
  std::vector<Mark> marks;
};

// Constraints and a validator on members that see through an optional and an
// indirect to the value they bound.
struct Wrapped {
  [[= range{.min = 1}]] std::optional<std::int32_t> maybe{};
  [[= range{.min = 1}]] std::indirect<std::int32_t> boxed{1};
  [[= check<&is_even>]] std::optional<std::indirect<std::int32_t>> both{};
  [[= items{.max = 1}]] std::optional<std::vector<Row>> rows{};
};

// Every value in it is an issue, and each check of one is counted.
struct Noisy {
  [[= check<&is_never>]] std::int32_t value{};
};

struct Crowd {
  std::vector<Noisy> listed;
  std::map<std::string, Noisy> sorted;
  std::unordered_map<std::string, Noisy> hashed;
  Noisy last;
};

// A map that iterates in an order of its own, and one with no order.
struct Ledgers {
  std::map<std::string, Row, std::greater<>> descending;
  std::unordered_map<std::string, Row> unordered;
};

// A flattened class: its members are the enclosing object's, at its path, and
// its validators take the part of the object it is.
struct Window;
Status is_window(const Window& window);

struct[[= check<&is_window>]] Window {
  [[= range{.min = 0}]] std::int32_t offset{};
  [[ = schemacpp::name{"page_size"}, = range{.min = 1, .max = 100} ]] std::int32_t size{
      1};
};

Status is_window(const Window& window) {
  ++calls.window;
  return window.offset % window.size == 0 ? Status{}
                                          : reject("must start on a page boundary");
}

struct Listing {
  [[= length{.min = 1}]] std::string query{"q"};
  [[= flatten]] Window window;
};

struct Search {
  std::vector<Listing> listings;
};

// Constrained at every level of a recursive model.
struct Tree {
  [[= range{.min = 0}]] std::int32_t weight{};
  std::vector<Tree> children;
};

// A chain that can nest past what JSON holds.
struct Link {
  [[= range{.min = 0}]] std::int32_t weight{};
  std::optional<std::indirect<Link>> next;
};

// The same chain, linked through a flattened member, which is no object of its
// own in JSON and so no level of nesting.
struct Step;

struct Hop {
  std::optional<std::indirect<Step>> next;
};

struct Step {
  [[= range{.min = 0}]] std::int32_t weight{};
  [[= flatten]] Hop hop;
};

// What encode() refuses, beside a constraint.
enum class Color : std::uint8_t { red, green };

struct Refused {
  Color color{};
  std::string text{};
  double ratio{};
  [[= range{.min = 0}]] std::int32_t count{};
};

// Encodable only: a const member, and text the value borrows.
struct Borrowed {
  [[= range{.min = 1}]] const std::int32_t count;
  std::string_view label;
};

// No constraint and no validator anywhere.
struct Plain {
  std::int32_t count{};
  std::optional<std::string> label;
  std::vector<std::map<std::string, double>> samples;
  std::variant<Gap> gap;
};

// A recursive type with none.
struct Folder {
  std::string name;
  std::vector<Folder> folders;
};

// A type whose only check is deep inside it.
struct Deep {
  std::vector<std::optional<std::map<std::string, std::variant<Gap, Label>>>> layers;
};

// A type whose only check is its class's validator.
struct Span;
Status is_span(const Span& span);

struct[[= check<&is_span>]] Span {
  std::int32_t from{};
  std::int32_t to{};
};

Status is_span(const Span& span) {
  return span.from <= span.to ? Status{} : reject("must not end before it starts");
}

// A type whose only check is a flattened class's validator.
struct Paged {
  std::string query;
  [[= flatten]] Window window;
};

// A pattern is the schema's alone, so a type with nothing else has no check.
struct Digits {
  [[= pattern{"^[0-9]+$"}]] std::string text;
};

// A value of every shape, each part of it valid.
[[nodiscard]] Nested nested() {
  return Nested{
      .row = {.age = 1},
      .maybe = std::nullopt,
      .rows = {{.age = 0}},
      .pair = {Row{.age = 0}, Row{.age = 2}},
      .boxed = std::indirect<Row>(Row{.age = 3}),
      .maybe_boxed = std::nullopt,
      .by_name = {{"ada", {.age = 4}}},
      .mark = Disc{.radius = 1.0},
      .marks = {Label{.text = "a"}, Gap{.width = -1}},
  };
}

// A chain of `length` links, the innermost of which has `weight`.
[[nodiscard]] Link chain(const std::size_t length, const std::int32_t weight) {
  Link first{.weight = weight, .next = std::nullopt};
  for (std::size_t made = 1; made < length; ++made) {
    first = Link{.weight = 0, .next = std::indirect<Link>(std::move(first))};
  }
  return first;
}

// ---- Helpers -----------------------------------------------------------------

// Each issue as `kind path reason`, so a failed comparison shows all three.
[[nodiscard]] std::vector<std::string> issue_lines(const schemacpp::Error& error) {
  std::vector<std::string> lines{};
  for (const auto& issue : error.issues) {
    const std::string_view kind = schemacpp::enumerator_name(issue.kind);
    lines.push_back(std::string{kind.empty() ? "an undeclared enumerator" : kind} +
                    " " + schemacpp::json_path(issue.path) + " " + issue.reason);
  }
  return lines;
}

// The issues of a value that must be invalid. Its JSON must then fail to decode
// with the same Error, issue for issue and word for word: the value has every
// member its JSON has, so the two walks check the same things.
template <typename Type>
[[nodiscard]] std::vector<std::string> violations(const Type& value) {
  const Status status = validate(value);
  REQUIRE_FALSE(status);
  const auto encoded = schemacpp::encode(value);
  REQUIRE(encoded);
  const auto decoded = schemacpp::decode<Type>(*encoded);
  REQUIRE_FALSE(decoded);
  CHECK(status.error().issues == decoded.error().issues);
  CHECK(status.error().message == decoded.error().message);
  CHECK(status.error().model_message == decoded.error().model_message);
  return issue_lines(status.error());
}

// Whether a value is valid, which its JSON then decodes to say as well.
template <typename Type> [[nodiscard]] bool valid(const Type& value) {
  const auto encoded = schemacpp::encode(value);
  REQUIRE(encoded);
  CHECK(schemacpp::decode<Type>(*encoded).has_value() == validate(value).has_value());
  return validate(value).has_value();
}

using Lines = std::vector<std::string>;

} // namespace

// ---- What is decided at compile time ------------------------------------------

static_assert(schemacpp::detail::has_checks_v<Ranged>);
static_assert(schemacpp::detail::has_checks_v<Interval>);
static_assert(schemacpp::detail::has_checks_v<Nested>);
static_assert(schemacpp::detail::has_checks_v<std::vector<Row>>);
static_assert(schemacpp::detail::has_checks_v<Mark>);
static_assert(schemacpp::detail::has_checks_v<Tree>);
static_assert(schemacpp::detail::has_checks_v<Deep>);
static_assert(schemacpp::detail::has_checks_v<Paged>);
static_assert(schemacpp::detail::has_checks_v<Span>);
static_assert(schemacpp::detail::has_checks_v<Noisy>);
static_assert(schemacpp::detail::has_checks_v<Step>);
static_assert(schemacpp::detail::has_checks_v<Borrowed>);

static_assert(!schemacpp::detail::has_checks_v<Plain>);
static_assert(!schemacpp::detail::has_checks_v<Folder>);
static_assert(!schemacpp::detail::has_checks_v<Gap>);
static_assert(!schemacpp::detail::has_checks_v<std::variant<Gap>>);
static_assert(!schemacpp::detail::has_checks_v<std::int32_t>);
static_assert(!schemacpp::detail::has_checks_v<std::string>);
static_assert(!schemacpp::detail::has_checks_v<schemacpp::Json>);
static_assert(!schemacpp::detail::has_checks_v<std::map<std::string, Folder>>);
static_assert(!schemacpp::detail::has_checks_v<Digits>);

static_assert([] {
  Folder root{"old", {{"child", {}}}};
  const auto* children = root.folders.data();
  schemacpp::patch_t<Folder> rename{};
  rename.name = "new";
  return schemacpp::apply_patch(root, rename) && root.name == "new" &&
         root.folders.data() == children;
}());

TEST_CASE("a patch distinguishes omission, replacement and explicit null") {
  using Update = schemacpp::patch_t<Trip>;
  static_assert(schemacpp::ToolArguments<Update>);
  static_assert(
      schemacpp::schema_v<Update> ==
      R"({"additionalProperties":false,"properties":{"from":{"type":"string"},)"
      R"("to":{"maxLength":4,"type":"string"},)"
      R"("passengers":{"anyOf":[{"type":"integer"},{"type":"null"}]}},)"
      R"("required":[],"type":"object"})");
  Trip trip{.from = "Lima", .to = "Oslo", .passengers = 4};
  auto patch = schemacpp::decode<Update>(R"({"passengers":null})");
  REQUIRE(patch);
  CHECK_FALSE(patch->from);
  REQUIRE(patch->passengers.has_value());
  CHECK_FALSE(*patch->passengers);
  CHECK(validate(*patch));
  CHECK(schemacpp::encode(*patch)->text == R"({"passengers":null})");
  REQUIRE(schemacpp::apply_patch(trip, *patch));
  CHECK_FALSE(trip.passengers);
  CHECK(trip.from == "Lima");
  CHECK(trip.to == "Oslo");
  CHECK_FALSE(schemacpp::decode<Update>(R"({"from":null})"));
  CHECK_FALSE(schemacpp::decode<Update>(R"({"passengers":3})"));
  CHECK_FALSE(schemacpp::decode<Update>(R"({"typo":2})"));
  patch->passengers = 3;
  CHECK_FALSE(validate(*patch));
  CHECK_FALSE(schemacpp::apply_patch(trip, *patch));
  CHECK_FALSE(trip.passengers);
  patch->passengers = 6;
  REQUIRE(schemacpp::apply_patch(trip, *patch));
  CHECK(trip.passengers == 6);
  patch->passengers = std::nullopt;
  CHECK(schemacpp::encode(*patch)->text == "{}");
  REQUIRE(schemacpp::apply_patch(trip, *patch));
  CHECK(trip.passengers == 6);
  patch->passengers.emplace();
  CHECK(schemacpp::encode(*patch)->text == R"({"passengers":null})");
}

TEST_CASE("a patch checks the whole flattened model before changing it") {
  using Update = schemacpp::patch_t<Listing>;
  Listing listing{.query = "old", .window = {.offset = 6, .size = 2}};
  CHECK_FALSE(schemacpp::decode<Update>(R"({"page_size":0})"));
  auto change = schemacpp::decode<Update>(R"({"page_size":4,"query":"new"})");
  REQUIRE(change);
  const auto status = schemacpp::apply_patch(listing, *change);
  REQUIRE_FALSE(status);
  CHECK(status.error().message == "$ must start on a page boundary");
  CHECK(listing.query == "old");
  CHECK(listing.window.size == 2);
  change->window.size = 3;
  REQUIRE(schemacpp::apply_patch(listing, *change));
  CHECK(listing.query == "new");
  CHECK(listing.window.size == 3);
  CHECK(listing.window.offset == 6);
}

// ---- Constraints -------------------------------------------------------------

TEST_CASE("validate reports a value past its range as decoding does") {
  const Status status = validate(Ranged{.v = 99});
  REQUIRE_FALSE(status);
  CHECK(status.error().issues ==
        std::vector<schemacpp::Issue>{{.kind = IssueKind::violated_constraint,
                                       .path = {"v"},
                                       .reason = "must be at most 10"}});
  CHECK(status.error().message == "$.v must be at most 10");
  CHECK(status.error().model_message == "$.v must be at most 10");

  CHECK(validate(Ranged{.v = 0}));
  CHECK(validate(Ranged{.v = 10}));
  CHECK(violations(Ranged{.v = -1}) ==
        Lines{"violated_constraint $.v must be at least 0"});
}

TEST_CASE("validate checks integer ranges at and around each bound") {
  CHECK(valid(Ages{.inclusive = 0, .exclusive = 1, .at_least = 1}));
  CHECK(valid(Ages{.inclusive = 150, .exclusive = 9, .at_least = 4000000000U}));
  CHECK(violations(Ages{.inclusive = 151, .exclusive = 0, .at_least = 0}) ==
        Lines{"violated_constraint $.inclusive must be at most 150",
              "violated_constraint $.exclusive must be greater than 0",
              "violated_constraint $.at_least must be at least 1"});
  CHECK(violations(Ages{.inclusive = -1, .exclusive = 10}) ==
        Lines{"violated_constraint $.inclusive must be at least 0",
              "violated_constraint $.exclusive must be less than 10"});
}

TEST_CASE("validate checks a floating-point value once, as the value it is") {
  CHECK(valid(Shares{.share = 1.0, .below = 2.25F}));
  CHECK(violations(Shares{.share = 0.0}) ==
        Lines{"violated_constraint $.share must be greater than 0"});
  CHECK(violations(Shares{.share = 1.5, .positive = -0.5}) ==
        Lines{"violated_constraint $.share must be at most 1",
              "violated_constraint $.positive must be at least 0"});

  // A float that is its exclusive bound. Decoding reaches it only from a number
  // that rounds onto the bound, and says so; the value itself is just on it.
  const Status on_bound = validate(Shares{.below = 2.5F});
  REQUIRE_FALSE(on_bound);
  CHECK(issue_lines(on_bound.error()) ==
        Lines{"violated_constraint $.below must be less than 2.5"});
  const auto rounded =
      schemacpp::decode<Shares>(R"({"below":2.4999999999,"positive":0,"share":0.5})");
  REQUIRE_FALSE(rounded);
  CHECK(rounded.error().model_message ==
        "$.below must be less than 2.5 even once rounded to single precision");
  CHECK(validate(Shares{.below = std::nextafter(2.5F, 0.0F)}));
}

TEST_CASE("a NaN is within no range, and an infinity within those it is inside") {
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double infinity = std::numeric_limits<double>::infinity();
  const Status not_a_number = validate(Shares{.share = nan, .positive = nan});
  REQUIRE_FALSE(not_a_number);
  CHECK(issue_lines(not_a_number.error()) ==
        Lines{"violated_constraint $.share must be greater than 0",
              "violated_constraint $.positive must be at least 0"});
  // An infinity above a lower bound meets it, and is encode()'s to refuse.
  CHECK(validate(Shares{.positive = infinity}));
  CHECK_FALSE(schemacpp::encode(Shares{.positive = infinity}));
  const Status below = validate(Shares{.positive = -infinity});
  REQUIRE_FALSE(below);
  CHECK(below.error().message == "$.positive must be at least 0");

  const Status steps = validate(Steps{.quarter = infinity, .step = nan});
  REQUIRE_FALSE(steps);
  CHECK(issue_lines(steps.error()) ==
        Lines{"violated_constraint $.quarter must be a multiple of 0.25",
              "violated_constraint $.step must be a multiple of 0.75"});
}

TEST_CASE("validate checks multiples exactly") {
  CHECK(valid(Steps{.five = -15, .quarter = 2.75, .step = 2.25F, .both = 18}));
  CHECK(violations(Steps{.five = 7, .quarter = 0.3, .step = 1.0F, .both = 10}) ==
        Lines{"violated_constraint $.five must be a multiple of 5",
              "violated_constraint $.quarter must be a multiple of 0.25",
              "violated_constraint $.step must be a multiple of 0.75",
              "violated_constraint $.both must be a multiple of 3"});
  // Each constraint of a member that the value misses is reported.
  CHECK(violations(Steps{.both = 22}) ==
        Lines{"violated_constraint $.both must be at most 20",
              "violated_constraint $.both must be a multiple of 3"});
}

TEST_CASE("validate counts a string's code points and leaves its pattern alone") {
  CHECK(valid(Texts{.short_name = "\xC3\xA9\xC3\xA9\xC3\xA9", .digits = "not digits"}));
  CHECK(violations(Texts{.short_name = "", .digits = "1"}) ==
        Lines{"violated_constraint $.short_name must have at least 1 character"});
  CHECK(violations(Texts{.short_name = "abcd", .digits = "1"}) ==
        Lines{"violated_constraint $.short_name must have at most 3 characters"});
}

TEST_CASE("validate counts a vector's items") {
  CHECK(valid(Lists{.pair = {1, 2}}));
  CHECK(violations(Lists{.pair = {}}) ==
        Lines{"violated_constraint $.pair must have at least 1 item"});
  CHECK(violations(Lists{.pair = {1, 2, 3}}) ==
        Lines{"violated_constraint $.pair must have at most 2 items"});
}

TEST_CASE("validate reports a renamed member under its wire name") {
  CHECK(violations(Budget{.limit = 0}) ==
        Lines{"violated_constraint $.max_tokens must be at least 1"});
}

TEST_CASE("validate checks a member that holds its default") {
  // Decoding leaves an absent member at its default without a check, since no
  // input set it. To validate(), the default is the value the member has.
  REQUIRE(schemacpp::decode<Counter>("{}"));
  CHECK(violations(Counter{}) ==
        Lines{"violated_constraint $.count must be at least 1"});
  CHECK(validate(Counter{.count = 1}));
}

// ---- Validators --------------------------------------------------------------

TEST_CASE("validate runs member validators, and tells the host and the model apart") {
  CHECK(valid(Trip{.passengers = 2}));
  const Trip trip{.from = "Rome", .to = "Paris", .passengers = 3};
  CHECK(violations(trip) ==
        Lines{"failed_check $.from must be a known city",
              "violated_constraint $.to must have at most 4 characters",
              "failed_check $.passengers must be even"});
  const Status status = validate(trip);
  REQUIRE_FALSE(status);
  CHECK(status.error().model_message == "$.from must be a known city\n"
                                        "$.to must have at most 4 characters\n"
                                        "$.passengers must be even");
  CHECK(status.error().message == "$.from names Rome, which the gazetteer lacks\n"
                                  "$.to must have at most 4 characters\n"
                                  "$.passengers must be even");
  // A disengaged optional has no value for its validator.
  CHECK(validate(Trip{.passengers = std::nullopt}));
}

TEST_CASE(
    "a member's validators run in order, after its constraints, until one fails") {
  calls = {};
  CHECK(violations(Title{.text = "a title that is too long"}) ==
        Lines{"violated_constraint $.text must have at most 16 characters"});
  // Counted twice from here on: violations() decodes the value's JSON as well.
  CHECK(calls.nonempty == 0);
  CHECK(calls.capitalized == 0);

  CHECK(violations(Title{.text = ""}) ==
        Lines{"failed_check $.text must not be empty"});
  CHECK(calls.nonempty == 2);
  CHECK(calls.capitalized == 0);

  CHECK(violations(Title{.text = "lower"}) ==
        Lines{"failed_check $.text must be capitalized"});
  CHECK(valid(Title{.text = "Upper"}));
}

TEST_CASE("a class validator runs once every member of the object is valid") {
  calls = {};
  CHECK(valid(Interval{.low = 1, .high = 2}));
  CHECK(calls.ordered == 3);

  calls = {};
  CHECK(violations(Interval{.low = 3, .high = 2}) ==
        Lines{"failed_check $ must have low at most high"});
  CHECK(calls.ordered == 2);

  // A member that misses its constraint keeps the class validator from running.
  calls = {};
  CHECK(violations(Interval{.low = -1, .high = -2}) ==
        Lines{"violated_constraint $.low must be at least 0"});
  CHECK(calls.ordered == 0);

  // A class validator is reason enough to walk to an object, wherever it is.
  CHECK(valid(Span{.from = 1, .to = 1}));
  CHECK(violations(std::vector<Span>{{.from = 1, .to = 2}, {.from = 2, .to = 1}}) ==
        Lines{"failed_check $[1] must not end before it starts"});
}

// ---- Shapes ------------------------------------------------------------------

TEST_CASE("validate walks optionals, vectors, arrays, indirects, maps, and variants") {
  CHECK(valid(nested()));

  const Nested broken{
      .row = {.age = -1},
      .maybe = Row{.age = -2},
      .rows = {{.age = 0}, {.age = -3}},
      .pair = {Row{.age = -4}, Row{.age = 0}},
      .boxed = std::indirect<Row>(Row{.age = -5}),
      .maybe_boxed = std::indirect<Row>(Row{.age = -6}),
      .by_name = {{"zed", {.age = -8}}, {"a b", {.age = -7}}, {"ok", {.age = 0}}},
      .mark = Disc{.radius = 0.0},
      .marks = {Gap{}, Label{.text = ""}, Disc{.radius = -1.0}},
  };
  CHECK(violations(broken) ==
        Lines{"violated_constraint $.row.age must be at least 0",
              "violated_constraint $.maybe.age must be at least 0",
              "violated_constraint $.rows[1].age must be at least 0",
              "violated_constraint $.pair[0].age must be at least 0",
              "violated_constraint $.boxed.age must be at least 0",
              "violated_constraint $.maybe_boxed.age must be at least 0",
              R"(violated_constraint $.by_name["a b"].age must be at least 0)",
              "violated_constraint $.by_name.zed.age must be at least 0",
              "violated_constraint $.mark.radius must be greater than 0",
              "violated_constraint $.marks[1].text must have at least 1 character",
              "violated_constraint $.marks[2].radius must be greater than 0"});
}

TEST_CASE("validate checks a root that is not an object") {
  CHECK(violations(std::vector<Row>{{.age = 0}, {.age = -1}}) ==
        Lines{"violated_constraint $[1].age must be at least 0"});
  CHECK(violations(std::optional<Row>{Row{.age = -1}}) ==
        Lines{"violated_constraint $.age must be at least 0"});
  CHECK(validate(std::optional<Row>{}));
  CHECK(violations(Mark{Label{.text = ""}}) ==
        Lines{"violated_constraint $.text must have at least 1 character"});
  CHECK(violations(std::map<std::string, Row>{{"", {.age = -1}}}) ==
        Lines{R"(violated_constraint $[""].age must be at least 0)"});
}

TEST_CASE("a member's constraints see through its optional and its indirect") {
  CHECK(valid(Wrapped{}));
  CHECK(valid(Wrapped{.maybe = 1,
                      .boxed = std::indirect<std::int32_t>(2),
                      .both = std::indirect<std::int32_t>(4),
                      .rows = std::vector<Row>{{.age = 0}}}));
  CHECK(violations(Wrapped{.maybe = 0,
                           .boxed = std::indirect<std::int32_t>(0),
                           .both = std::indirect<std::int32_t>(3),
                           .rows = std::vector<Row>{{.age = 0}, {.age = 1}}}) ==
        Lines{"violated_constraint $.maybe must be at least 1",
              "violated_constraint $.boxed must be at least 1",
              "failed_check $.both must be even",
              "violated_constraint $.rows must have at most 1 item"});
  // An items maximum is checked first, as decoding checks it before reading
  // any row. Within it, what a member holds is checked before the member is.
  CHECK(violations(Wrapped{.rows = std::vector<Row>{{.age = -1}, {.age = 1}}}) ==
        Lines{"violated_constraint $.rows must have at most 1 item"});
  CHECK(violations(Wrapped{.rows = std::vector<Row>{{.age = -1}}}) ==
        Lines{"violated_constraint $.rows[0].age must be at least 0"});
}

TEST_CASE(
    "validate visits a map's entries in key order, whatever order it iterates in") {
  Ledgers ledgers{};
  for (const std::string_view key : {"b", "a", "d", "c"}) {
    ledgers.descending.emplace(key, Row{.age = -1});
    ledgers.unordered.emplace(key, Row{.age = -1});
  }
  CHECK(violations(ledgers) ==
        Lines{"violated_constraint $.descending.a.age must be at least 0",
              "violated_constraint $.descending.b.age must be at least 0",
              "violated_constraint $.descending.c.age must be at least 0",
              "violated_constraint $.descending.d.age must be at least 0",
              "violated_constraint $.unordered.a.age must be at least 0",
              "violated_constraint $.unordered.b.age must be at least 0",
              "violated_constraint $.unordered.c.age must be at least 0",
              "violated_constraint $.unordered.d.age must be at least 0"});
}

TEST_CASE("a flattened member's fields are checked at the enclosing object's path") {
  calls = {};
  CHECK(valid(Listing{.window = {.offset = 20, .size = 10}}));
  CHECK(calls.window == 3);

  CHECK(violations(Listing{.query = "", .window = {.offset = -1, .size = 0}}) ==
        Lines{"violated_constraint $.query must have at least 1 character",
              "violated_constraint $.offset must be at least 0",
              "violated_constraint $.page_size must be at least 1"});

  // The flattened class's validator takes the part of the object it is, once
  // its members are valid, and whatever the enclosing object's other members are.
  calls = {};
  CHECK(violations(Listing{.query = "", .window = {.offset = 5, .size = 10}}) ==
        Lines{"violated_constraint $.query must have at least 1 character",
              "failed_check $ must start on a page boundary"});
  CHECK(calls.window == 2);

  CHECK(violations(Search{.listings = {Listing{}, Listing{.window = {.size = 101}}}}) ==
        Lines{"violated_constraint $.listings[1].page_size must be at most 100"});
  CHECK(violations(Paged{.query = "q", .window = {.offset = 1, .size = 2}}) ==
        Lines{"failed_check $ must start on a page boundary"});
}

TEST_CASE("validate checks every level of a recursive value") {
  const Tree tree{
      .weight = 1,
      .children = {{.weight = -1, .children = {{.weight = -2, .children = {}}}},
                   {.weight = 0, .children = {{.weight = -3, .children = {}}}}}};
  // A member's issue comes before those inside the members after it.
  CHECK(
      violations(tree) ==
      Lines{"violated_constraint $.children[0].weight must be at least 0",
            "violated_constraint $.children[0].children[0].weight must be at least 0",
            "violated_constraint $.children[1].children[0].weight must be at least 0"});
}

// ---- Limits ------------------------------------------------------------------

TEST_CASE("validate stops past max_issues, as decoding does") {
  Many many{};
  many.rows.assign(schemacpp::max_issues + 1, Row{.age = -1});
  const Status status = validate(many);
  REQUIRE_FALSE(status);
  CHECK(status.error().issues.size() == schemacpp::max_issues);
  CHECK(status.error().truncated);
  CHECK(status.error().issues.back().path ==
        std::vector<schemacpp::PathSegment>{"rows", schemacpp::max_issues - 1, "age"});
  CHECK(status.error().message.ends_with(
      "$.rows[63].age must be at least 0\n"
      "further issues past the first 64 were not reported"));
  CHECK(violations(many).size() == schemacpp::max_issues);

  // Exactly max_issues are all reported, and nothing says that more were not.
  many.rows.pop_back();
  CHECK(violations(many).size() == schemacpp::max_issues);
  CHECK(validate(many).error().message.ends_with("$.rows[63].age must be at least 0"));
  CHECK_FALSE(validate(many).error().truncated);
  many.rows.pop_back();
  CHECK_FALSE(validate(many).error().truncated);
}

TEST_CASE("validate stops walking once its report is full") {
  // The report fills in the vector, in the map, in the unordered map, or at
  // the last member. The issue past the last one it keeps is what stops the
  // walk, and nothing after that one is visited.
  for (const std::size_t listed : {200UZ, 60UZ, 50UZ, 44UZ}) {
    Crowd crowd{};
    crowd.listed.assign(listed, Noisy{});
    for (std::size_t made = 0; made < 10; ++made) {
      crowd.sorted.emplace(std::to_string(made), Noisy{});
      crowd.hashed.emplace(std::to_string(made), Noisy{});
    }
    calls = {};
    const Status status = validate(crowd);
    REQUIRE_FALSE(status);
    CHECK(status.error().issues.size() == schemacpp::max_issues);
    CHECK(calls.never == schemacpp::max_issues + 1);
  }

  // One issue fewer is every issue, and every value is visited to find them.
  Crowd crowd{};
  crowd.listed.assign(schemacpp::max_issues - 1, Noisy{});
  calls = {};
  const Status status = validate(crowd);
  REQUIRE_FALSE(status);
  CHECK(calls.never == schemacpp::max_issues);
  CHECK(status.error().message.ends_with("$.last.value is never valid"));
}

TEST_CASE("a scalar variant at the JSON depth limit still has its checks") {
  struct[[= schemacpp::transparent]] Weight {
    [[= range{.min = 1}]] int amount;
  };
  struct Branch {
    [[= schemacpp::skip_null]] std::optional<std::indirect<Branch>> next{};
    [[= schemacpp::extra]] std::map<std::string, std::variant<Weight>> values{};
  };
  Branch root{};
  auto* leaf = &root;
  for (std::size_t i = 1; i < schemacpp::max_json_depth; ++i) {
    leaf = &*leaf->next.emplace();
  }
  leaf->values.emplace("weight", Weight{0});
  const auto json = schemacpp::encode(root);
  REQUIRE(json);
  const auto decoded = schemacpp::decode<Branch>(*json);
  REQUIRE_FALSE(decoded);
  const auto checked = schemacpp::encode(root, {.validate = true});
  REQUIRE_FALSE(checked);
  CHECK(checked.error().issues == decoded.error().issues);
  leaf->values.at("weight") = Weight{1};
  CHECK(validate(root));
}

TEST_CASE("validate walks no deeper than JSON nests") {
  // max_json_depth objects nest in JSON, and the innermost is checked.
  const Link deepest = chain(schemacpp::max_json_depth, -1);
  REQUIRE(schemacpp::encode(deepest));
  const Status status = validate(deepest);
  REQUIRE_FALSE(status);
  REQUIRE(status.error().issues.size() == 1);
  CHECK(status.error().issues[0].path.size() == schemacpp::max_json_depth);
  CHECK(status.error().issues[0].reason == "must be at least 0");

  // One more is in no JSON: encode() refuses the value, and validate() leaves
  // it to, so that a value nested without bound does not recurse without one.
  const Link too_deep = chain(schemacpp::max_json_depth + 1, -1);
  CHECK(validate(too_deep));
  const auto encoded = schemacpp::encode(too_deep);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().message.ends_with(
      "is an array or object nested more than 256 deep, so the value cannot be JSON"));

  // A flattened member is no level of its own: max_json_depth steps nest too.
  Step step{.weight = -1, .hop = {.next = std::nullopt}};
  for (std::size_t made = 1; made < schemacpp::max_json_depth; ++made) {
    step = Step{.weight = 0, .hop = {.next = std::indirect<Step>(std::move(step))}};
  }
  REQUIRE(schemacpp::encode(step));
  CHECK(violations(step).size() == 1);
}

// ---- What is left to encode() ------------------------------------------------

TEST_CASE("validate leaves what encode() refuses to encode()") {
  constexpr auto undeclared = static_cast<Color>(7);
  const Refused refused{.color = undeclared,
                        .text = "\xC3",
                        .ratio = std::numeric_limits<double>::quiet_NaN(),
                        .count = 1};
  CHECK(validate(refused));
  CHECK_FALSE(schemacpp::encode(refused));

  // The constraints of such a value are still checked.
  const Status status = validate(Refused{.color = undeclared, .count = -1});
  REQUIRE_FALSE(status);
  CHECK(status.error().message == "$.count must be at least 0");
}

TEST_CASE("validate passes over an indirect and a variant that hold no value") {
  Wrapped wrapped{.both = std::indirect<std::int32_t>(3)};
  const auto taken = std::move(wrapped.boxed);
  const auto also_taken = std::move(*wrapped.both);
  REQUIRE(wrapped.boxed.valueless_after_move());
  REQUIRE(wrapped.both->valueless_after_move());
  CHECK(validate(wrapped));
  CHECK_FALSE(schemacpp::encode(wrapped));
  CHECK(*taken == 1);
  CHECK(*also_taken == 3);

  Nested holder = nested();
  holder.boxed = std::indirect<Row>(Row{.age = -1});
  REQUIRE_FALSE(validate(holder));
  const auto row = std::move(holder.boxed);
  CHECK(validate(holder));
  CHECK(row->age == -1);

  struct ThrowingText {
    // NOLINTNEXTLINE(google-explicit-constructor): the conversion is the point.
    operator std::string() const { throw 1; }
  };
  Mark mark{Label{.text = ""}};
  REQUIRE_FALSE(validate(mark));
  try {
    mark.emplace<Label>(ThrowingText{});
  } catch (const int) {
  }
  REQUIRE(mark.valueless_by_exception());
  CHECK(validate(mark));
  CHECK_FALSE(schemacpp::encode(mark));
}

// ---- Types -------------------------------------------------------------------

TEST_CASE("validate takes what encode() takes") {
  // A value that decoding could not fill, since it only reads.
  const Status status = validate(Borrowed{.count = 0, .label = "borrowed"});
  REQUIRE_FALSE(status);
  CHECK(issue_lines(status.error()) ==
        Lines{"violated_constraint $.count must be at least 1"});
  CHECK(validate(Borrowed{.count = 1, .label = "borrowed"}));
}

TEST_CASE("a type with no constraint and no validator is always valid") {
  CHECK(validate(Plain{}));
  CHECK(
      validate(Plain{.count = -1, .label = "", .samples = {{{"x", -1.0}}}, .gap = {}}));
  CHECK(validate(
      Folder{.name = "/", .folders = {Folder{.name = "home", .folders = {}}}}));
  CHECK(validate(std::int32_t{-1}));
  CHECK(validate(std::string{"\xC3"}));
  CHECK(validate(schemacpp::Json{.text = "not JSON"}));

  // The one check in a type is found however deep it is.
  Deep deep{};
  deep.layers.emplace_back(std::in_place);
  deep.layers.back()->emplace("gap", Gap{.width = -1});
  CHECK(valid(deep));
  deep.layers.back()->emplace("label", Label{.text = ""});
  CHECK(
      violations(deep) ==
      Lines{
          "violated_constraint $.layers[0].label.text must have at least 1 character"});
}

namespace kind_union {

struct Step {
  [[= schemacpp::range{.min = 1, .max = 9}]] int size{1};
};

struct Plan {
  std::variant<std::monostate, Step, std::vector<Step>, std::string> steps;
};

} // namespace kind_union

TEST_CASE("validate walks whichever alternative a variant told apart by kind holds") {
  using kind_union::Plan;
  using kind_union::Step;

  CHECK(schemacpp::validate(Plan{}));
  CHECK(schemacpp::validate(Plan{.steps = std::string{"none"}}));
  CHECK(schemacpp::validate(Plan{.steps = Step{.size = 9}}));

  const auto one = schemacpp::validate(Plan{.steps = Step{.size = 10}});
  REQUIRE_FALSE(one);
  CHECK(one.error().message == "$.steps.size must be at most 9");

  const auto many =
      schemacpp::validate(Plan{.steps = std::vector{Step{.size = 2}, Step{.size = 0}}});
  REQUIRE_FALSE(many);
  CHECK(many.error().message == "$.steps[1].size must be at least 1");
}

namespace checked_defaults {

struct BadDefault {
  [[= schemacpp::range{.min = 1}]] int count{};
};

constexpr schemacpp::DecodeOptions check_defaults{.validate_defaults = true};

struct Counters {
  int member{};
  int inner{};
  int outer{};
};
inline Counters checks{};
inline int initial{};
int count_from_env() { return initial; }
schemacpp::Status positive(const int& value) {
  ++checks.member;
  return value > 0
             ? schemacpp::Status{}
             : schemacpp::fail("must be positive", "environment setting is invalid");
}

struct Policy {
  [[ = schemacpp::default_on_error, = schemacpp::check<&positive> ]] int count{
      count_from_env()};
  [[ = schemacpp::skip_null, = schemacpp::check<&positive> ]] std::optional<int>
      skipped{-1};
  [[= schemacpp::validator]] schemacpp::Status valid() const {
    ++checks.inner;
    return {};
  }
};

struct Request {
  Policy nested{};
  [[= schemacpp::flatten]] Policy flat;
  [[= schemacpp::validator]] schemacpp::Status valid() const {
    ++checks.outer;
    return {};
  }
};

inline int tool_calls{};
[[= schemacpp::tool{"Inspect a batch"}]] inline int inspect(BadDefault batch) {
  ++tool_calls;
  return batch.count;
}
[[= schemacpp::tool{"Use a function default"}]] inline int
    function_default([[= schemacpp::range{.min = 1}]] int count = 0) {
  return count;
}

struct RecoveredDefault {
  [[ = schemacpp::default_on_error, = schemacpp::range{.min = 1} ]] int zcount{};
};

// Unknown keys that sort before every declared key fill the report first.
std::string with_unknown_keys(const std::size_t count, const std::string_view tail) {
  std::string input{"{"};
  for (std::size_t i = 0; i < count; ++i) {
    input += "\"a" + std::to_string(100 + i) + "\":0,";
  }
  input += tail;
  input += "}";
  return input;
}

} // namespace checked_defaults

TEST_CASE("validate_defaults checks omitted and recovered initializers once") {
  using namespace checked_defaults;
  const auto view = schemacpp::JsonView::parse("{}").value();
  int calls = 0;
  const auto handler = schemacpp::bind_handler<BadDefault>(
      [&calls](BadDefault value) {
        ++calls;
        return value.count;
      },
      check_defaults);
  const auto expect_bad_default = [](const auto& result) {
    REQUIRE_FALSE(result);
    test_helpers::expect_one_issue(result.error(), IssueKind::violated_constraint,
                                   "$.count");
    CHECK(result.error().issues[0].from_default);
    CHECK(result.error().message == "default $.count must be at least 1");
    CHECK(result.error().model_message.empty());
  };
  expect_bad_default(schemacpp::decode<BadDefault>("{}", check_defaults));
  expect_bad_default(schemacpp::decode<BadDefault>(view, check_defaults));
  expect_bad_default(handler("{}"));
  expect_bad_default(handler(view));
  const auto supplied = handler(R"({"count":0})");
  REQUIRE_FALSE(supplied);
  CHECK_FALSE(supplied.error().issues[0].from_default);
  CHECK(supplied.error().model_message == "$.count must be at least 1");
  CHECK(calls == 0);
  CHECK(handler(R"({"count":1})"));
  CHECK(calls == 1);

  initial = 3;
  for (const auto text :
       {"{}", R"({"nested":{},"skipped":null})", R"({"nested":{"count":1},"count":2})",
        R"({"nested":{},"count":"bad"})"}) {
    CAPTURE(text);
    checks = {};
    const auto result = schemacpp::decode<Request>(text, check_defaults);
    if (std::string_view{text} == "{}") {
      REQUIRE_FALSE(result);
      CHECK(result.error().message ==
            "default $.nested.skipped environment setting is invalid");
      CHECK(result.error().model_message.empty());
      continue;
    }
    REQUIRE(result);
    CHECK_FALSE(result->flat.skipped);
    CHECK(checks.member == 2);
    CHECK(checks.inner == 2);
    CHECK(checks.outer == 1);
  }
}

TEST_CASE("failed recovery keeps client issues separate from invalid defaults") {
  using namespace checked_defaults;
  initial = 0;
  checks = {};
  int notices = 0;
  const auto result = schemacpp::decode<Request>(
      R"({"nested":{"count":1},"count":"bad","extra":false})", check_defaults,
      [&](const schemacpp::Error& error) {
        ++notices;
        test_helpers::expect_one_issue(error, IssueKind::wrong_type, "$.count");
        CHECK_FALSE(error.issues.front().from_default);
      });
  REQUIRE_FALSE(result);
  CHECK(notices == 1);
  const auto& error = result.error();
  REQUIRE(error.issues.size() == 2);
  CHECK(error.issues[0].kind == IssueKind::unknown_member);
  CHECK_FALSE(error.issues[0].from_default);
  CHECK(error.issues[1].kind == IssueKind::failed_check);
  CHECK(error.issues[1].from_default);
  CHECK(error.message.ends_with("default $.count environment setting is invalid"));
  CHECK(error.model_message.empty());
  CHECK(checks.member == 2);
  CHECK(checks.inner == 1);
  CHECK(checks.outer == 0);

  const auto tools = schemacpp::bind<^^checked_defaults>(check_defaults);
  REQUIRE(tools.size() == 2);
  tool_calls = 0;
  const auto rejected = tools[0].invoke("{}");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().stage == schemacpp::ErrorStage::invalid_default);
  CHECK(tool_calls == 0);
  CHECK(tools[0].invoke(R"({"count":2})"));
  CHECK(tool_calls == 1);
  CHECK(tools[1].invoke("{}")->text == "0");
  CHECK_FALSE(tools[1].invoke(R"({"count":0})"));
}

TEST_CASE("EncodeOptions::validate checks once and leaves the spelling alone") {
  using namespace checked_defaults;
  const auto bad = schemacpp::encode(BadDefault{}, {.validate = true});
  REQUIRE_FALSE(bad);
  test_helpers::expect_one_issue(bad.error(), IssueKind::violated_constraint,
                                 "$.count");
  CHECK(schemacpp::encode(BadDefault{.count = 1}, {.validate = true}));

  struct Reply {
    Policy policy;
    double step{};
    schemacpp::Json raw;
  };
  Reply reply{
      .policy = {.count = 2, .skipped = {}}, .step = 1e-7, .raw = {.text = "[ 1.0 ]"}};
  checks = {};
  const auto checked = schemacpp::encode(reply, {.validate = true});
  const auto verbatim = schemacpp::encode(
      reply, {.json = schemacpp::JsonSpelling::verbatim, .validate = true});
  std::string appended;
  REQUIRE(schemacpp::encode_into(reply, appended, {.validate = true}));
  REQUIRE(checked);
  REQUIRE(verbatim);
  CHECK(checks.member == 3);
  CHECK(checks.inner == 3);
  CHECK(checked->text == schemacpp::encode(reply)->text);
  CHECK(appended == checked->text);
  CHECK(verbatim->text.ends_with(R"("raw":[ 1.0 ],"step":1E-7})"));

  reply.policy.count = -1;
  CHECK(schemacpp::encode(reply));
  std::string output{"prefix"};
  CHECK_FALSE(schemacpp::encode_into(reply, output, {.validate = true}));
  CHECK(output == "prefix");
  const auto rejected = schemacpp::encode(reply, {.validate = true});
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().message == "$.policy.count environment setting is invalid");
  CHECK(rejected.error().model_message == "$.policy.count must be positive");

  for (const auto& result :
       {schemacpp::encode(std::numeric_limits<double>::quiet_NaN(), {.validate = true}),
        schemacpp::encode(std::string{"\xFF"}, {.validate = true}),
        schemacpp::encode(schemacpp::Json{.text = "["}, {.validate = true})}) {
    REQUIRE_FALSE(result);
    CHECK(result.error().issues.empty());
    CHECK(result.error().model_message.empty());
    CHECK_FALSE(result.error().message.empty());
  }
}

TEST_CASE("a failed default keeps its provenance in a full issue report") {
  using namespace checked_defaults;
  const auto expect = [](const auto& result, const std::size_t preceding,
                         const std::string_view path) {
    CAPTURE(preceding);
    REQUIRE_FALSE(result);
    const auto& error = result.error();
    const bool full = preceding + 1 > schemacpp::max_issues;
    CHECK(error.issues.size() == (full ? schemacpp::max_issues : preceding + 1));
    CHECK(error.truncated == full);
    CHECK(error.model_message.empty());
    REQUIRE_FALSE(error.issues.empty());
    const auto& last = error.issues.back();
    CHECK(last.from_default);
    CHECK(schemacpp::json_path(last.path) == path);
    CHECK(std::ranges::count_if(error.issues, &schemacpp::Issue::from_default) == 1);
    CHECK(error.message.contains("default " + std::string{path}));
  };
  int calls = 0;
  const auto omitted = schemacpp::bind_handler<BadDefault>(
      [&calls](BadDefault) { return ++calls; }, check_defaults);
  const auto recovered = schemacpp::bind_handler<RecoveredDefault>(
      [&calls](RecoveredDefault) { return ++calls; }, check_defaults);
  for (const std::size_t preceding : {std::size_t{63}, std::size_t{64}}) {
    const auto missing = with_unknown_keys(preceding, "");
    const auto omitted_input = missing.substr(0, missing.size() - 2) + "}";
    expect(schemacpp::decode<BadDefault>(omitted_input, check_defaults), preceding,
           "$.count");
    const auto tool = omitted(omitted_input);
    expect(tool, preceding, "$.count");
    CHECK(tool.error().stage == schemacpp::ErrorStage::invalid_default);

    const auto bad = with_unknown_keys(preceding, R"("zcount":"x")");
    expect(schemacpp::decode<RecoveredDefault>(bad, check_defaults), preceding,
           "$.zcount");
    const auto recovered_tool = recovered(bad);
    expect(recovered_tool, preceding, "$.zcount");
    CHECK(recovered_tool.error().stage == schemacpp::ErrorStage::invalid_default);
  }
  CHECK(calls == 0);

  // A report that overflows stops decoding before any default is read.
  const auto stopped = with_unknown_keys(70, "");
  const auto early = omitted(stopped.substr(0, stopped.size() - 2) + "}");
  REQUIRE_FALSE(early);
  CHECK(early.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(early.error().truncated);
  CHECK_FALSE(
      std::ranges::any_of(early.error().issues, &schemacpp::Issue::from_default));

  // Without the failed default, a full report of input issues stays model-safe.
  const auto ordinary =
      schemacpp::decode<RecoveredDefault>(with_unknown_keys(70, R"("zcount":2)"));
  REQUIRE_FALSE(ordinary);
  CHECK(ordinary.error().issues.size() == schemacpp::max_issues);
  CHECK(ordinary.error().truncated);
  CHECK_FALSE(ordinary.error().model_message.empty());
}

TEST_CASE("a strict duplicate past a full issue report stays visible") {
  using namespace checked_defaults;
  struct Nested {
    std::map<std::string, int> zvalues;
  };
  const auto input = with_unknown_keys(64, R"("zvalues":"{\"k\":1,\"k\":2}")");
  const auto decoded = schemacpp::decode<Nested>(
      input, {.coerce_structures = true, .reject_duplicate_keys = true});
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().issues.size() == schemacpp::max_issues);
  CHECK(decoded.error().truncated);
  CHECK(decoded.error().issues.back().kind == IssueKind::invalid_json);
  CHECK(schemacpp::json_path(decoded.error().issues.back().path) == "$.zvalues");
}
