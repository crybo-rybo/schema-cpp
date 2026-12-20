// DecodeOptions::require_all_members: recursive explicit presence across
// aggregates, containers, optionals, indirect, transparent, adapters, flatten,
// variants, aliases, non-wire members, default_on_error, validate_defaults,
// callbacks, structured paths, and bound tools without changing schemas.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {

using schemacpp::alias;
using schemacpp::check;
using schemacpp::DecodeOptions;
using schemacpp::default_on_error;
using schemacpp::default_tag;
using schemacpp::extra;
using schemacpp::fail;
using schemacpp::flatten;
using schemacpp::IssueKind;
using schemacpp::name;
using schemacpp::naming_rule;
using schemacpp::normalize;
using schemacpp::PathSegment;
using schemacpp::range;
using schemacpp::rename_all;
using schemacpp::skip;
using schemacpp::skip_null;
using schemacpp::Status;
using schemacpp::tag;
using schemacpp::transparent;
using schemacpp::validator;

constexpr DecodeOptions strict_members{.require_all_members = true};

// ---- Models ------------------------------------------------------------------

struct Leaf {
  int value = 7;
  std::string label = "init";
  bool operator==(const Leaf&) const = default;
};

struct[[= transparent]] TransparentLeaf {
  Leaf inner{};
  bool operator==(const TransparentLeaf&) const = default;
};

struct AdaptedWire {
  int x = 1;
  int y = 2;
};

class AdaptedPoint {
public:
  AdaptedPoint() = default;
  explicit AdaptedPoint(const int sum) : sum_{sum} {}
  [[nodiscard]] int sum() const noexcept { return sum_; }
  bool operator==(const AdaptedPoint&) const = default;

private:
  int sum_{};
};

int adapted_from_wire_calls = 0;

} // namespace

template <> struct schemacpp::adapter<AdaptedPoint> {
  using wire_type = AdaptedWire;

  static Result<AdaptedPoint> from_wire(const wire_type wire) {
    ++adapted_from_wire_calls;
    return AdaptedPoint{wire.x + wire.y};
  }

  static Result<wire_type> to_wire(const AdaptedPoint& value) {
    return wire_type{.x = value.sum(), .y = 0};
  }
};

namespace {

struct[[= tag{"circle"}]] Circle {
  double radius = 1.0;
  bool operator==(const Circle&) const = default;
};

struct[[= tag{"square"}]] Square {
  double side = 2.0;
  bool operator==(const Square&) const = default;
};

using Shape = std::variant<Circle, Square>;

struct[[ = tag{"plain"}, = default_tag ]] PlainNote {
  std::string text = "hi";
  bool operator==(const PlainNote&) const = default;
};

struct[[= tag{"code"}]] CodeNote {
  std::string lang = "cpp";
  bool operator==(const CodeNote&) const = default;
};

using Note = std::variant<PlainNote, CodeNote>;

using KindChoice = std::variant<int, Leaf>;

struct RecursiveNode {
  int id = 0;
  std::optional<std::indirect<RecursiveNode>> next{};
};

struct NestedModel {
  int count = 5;
  Leaf direct{};
  std::optional<Leaf> opt_leaf{};
  std::indirect<Leaf> boxed_leaf{};
  TransparentLeaf wrapped{};
  AdaptedPoint adapted{};
  std::vector<Leaf> list{};
  std::array<Leaf, 2> fixed{};
  std::map<std::string, Leaf> by_key{};
  std::tuple<int, Leaf> pair{};
  Shape shape = Circle{};
  KindChoice choice = 0;
};

struct EmptyModel {};

struct AliasedAndRenamed {
  [[= alias{"old_count"}]] int count = 10;
  [[ = name{"wire_label"}, = alias{"lbl"} ]] std::string label = "ok";
};

struct[[= rename_all{naming_rule::camel_case}]] CamelConfig {
  int max_retries = 3;
  std::string base_url = "https://example.test";
};

struct NonWireModel {
  [[= skip]] int hidden = 42;
  int visible = 1;
  [[= extra]] std::map<std::string, Leaf> extensions{};
};

struct FlattenedPart {
  [[= skip]] int internal = 9;
  int page = 1;
  std::string cursor = "start";
};

struct FlattenedHost {
  std::string query = "all";
  [[= flatten]] FlattenedPart paging = {.internal = 9, .page = 2, .cursor = "init"};
};

struct OptionalModes {
  std::optional<int> plain_empty{};
  std::optional<int> plain_init = 7;
  [[= skip_null]] std::optional<int> skipped_empty;
  [[= skip_null]] std::optional<int> skipped_init = 9;
  [[= skip_null]] std::optional<Leaf> skipped_object;
};

struct[[= skip_null]] ClassSkipNull {
  std::optional<int> a;
  std::optional<Leaf> b;
};

struct RecoverableConfig {
  [[ = default_on_error, = range{.min = 1, .max = 10} ]] int good_default = 5;
  [[ = default_on_error, = range{.min = 1, .max = 10} ]] int bad_default = 0;
  [[ = skip_null, = default_on_error ]] std::optional<int> skipped_opt;
  [[ = default_on_error, = alias{"old_limit"},
     = range{.min = 1, .max = 100} ]] int limit = 20;
};

struct[[= default_on_error]] ClassRecoverable {
  int count = 3;
  [[= skip_null]] std::optional<std::string> tag_name;
};

struct NestedRecoverable {
  [[= default_on_error]] Leaf child = {.value = 11, .label = "fallback"};
};

// Instrumented callbacks to verify single-pass execution without duplicates.
struct CallbackCounts {
  int normalize_a{};
  int normalize_b{};
  int check_a{};
  int check_b{};
  int class_check{};
  int recoveries{};
};

CallbackCounts g_counts{};

void trim_a(std::string& text) {
  ++g_counts.normalize_a;
  if (!text.empty() && text.front() == ' ') {
    text.erase(0, 1);
  }
}

void trim_b(std::string& text) {
  ++g_counts.normalize_b;
  if (!text.empty() && text.front() == ' ') {
    text.erase(0, 1);
  }
}

Status check_a(const std::string& text) {
  ++g_counts.check_a;
  return text.empty() ? fail("must not be empty") : Status{};
}

Status check_b(const std::string& text) {
  ++g_counts.check_b;
  return text.empty() ? fail("must not be empty") : Status{};
}

struct Instrumented {
  [[ = normalize<&trim_a>, = check<&check_a> ]] std::string a = "a";
  [[ = default_on_error, = normalize<&trim_b>, = check<&check_b> ]] std::string b = "b";

  [[= validator]] Status whole() const {
    ++g_counts.class_check;
    return a == b ? fail("a and b must differ") : Status{};
  }
};

// ---- Helpers -----------------------------------------------------------------

[[nodiscard]] std::vector<std::string> issue_lines(const schemacpp::Error& error) {
  std::vector<std::string> lines{};
  for (const auto& issue : error.issues) {
    const std::string_view kind = schemacpp::enumerator_name(issue.kind);
    lines.push_back(std::string{kind} + " " + schemacpp::json_path(issue.path) + " " +
                    issue.reason);
  }
  return lines;
}

using Lines = std::vector<std::string>;

template <typename Type>
void check_all_sources_fail(const std::string_view text, const DecodeOptions& options,
                            const Lines& expected) {
  const auto from_text = schemacpp::decode<Type>(text, options);
  const auto from_json =
      schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}}, options);
  const auto parsed = schemacpp::JsonView::parse(text);
  REQUIRE(parsed.has_value());
  const auto from_view = schemacpp::decode<Type>(*parsed, options);
  for (const auto* result : {&from_text, &from_json, &from_view}) {
    REQUIRE_FALSE(result->has_value());
    CHECK(issue_lines(result->error()) == expected);
  }
}

template <typename Type>
[[nodiscard]] Type decode_all_sources_ok(const std::string_view text,
                                         const DecodeOptions& options) {
  const auto from_text = schemacpp::decode<Type>(text, options);
  const auto from_json =
      schemacpp::decode<Type>(schemacpp::Json{.text = std::string{text}}, options);
  const auto parsed = schemacpp::JsonView::parse(text);
  REQUIRE(parsed.has_value());
  const auto from_view = schemacpp::decode<Type>(*parsed, options);
  REQUIRE(from_text.has_value());
  REQUIRE(from_json.has_value());
  REQUIRE(from_view.has_value());
  CHECK(schemacpp::encode(*from_json)->text == schemacpp::encode(*from_text)->text);
  CHECK(schemacpp::encode(*from_view)->text == schemacpp::encode(*from_text)->text);
  return *from_text;
}

} // namespace

namespace strict_tools {

[[= schemacpp::tool{"Join parts"}]] inline std::string
    join_parts(std::string first, std::string second = "b", std::string third = "c") {
  return first + second + third;
}

[[= schemacpp::tool{"Search items"}]] inline std::string search_items(
    std::string query,
    [[ = skip_null, = default_on_error, = range{.min = 1} ]] std::optional<int> limit) {
  return query + ":" + (limit ? std::to_string(*limit) : "default");
}

[[= schemacpp::tool{"Measure leaf"}]] inline int measure_leaf(Leaf leaf) {
  return leaf.value;
}

} // namespace strict_tools

namespace {

class StrictToolbox {
public:
  [[= schemacpp::tool{"Step"}]] int step(int delta = 1) const { return base_ + delta; }

private:
  int base_{10};
};

// ---- Core recursive presence tests -------------------------------------------

TEST_CASE("require_all_members rejects absent defaults and accepts explicit values "
          "across text, Json, and JsonView") {
  // Default DecodeOptions keeps existing behavior.
  const auto relaxed = decode_all_sources_ok<Leaf>("{}", DecodeOptions{});
  CHECK(relaxed == Leaf{.value = 7, .label = "init"});

  // Empty aggregate has no declared wire members and succeeds.
  static_cast<void>(decode_all_sources_ok<EmptyModel>("{}", strict_members));

  // Omitted defaults fail in declaration order across all decode entry points.
  check_all_sources_fail<Leaf>("{}", strict_members,
                               Lines{"missing_member $.value is a required member",
                                     "missing_member $.label is a required member"});
  check_all_sources_fail<Leaf>(R"({"value":1})", strict_members,
                               Lines{"missing_member $.label is a required member"});

  const auto supplied =
      decode_all_sources_ok<Leaf>(R"({"value":7,"label":"init"})", strict_members);
  CHECK(supplied == Leaf{.value = 7, .label = "init"});
}

TEST_CASE("require_all_members applies recursively across nested aggregates, "
          "containers, optionals, indirect, transparent, adapters, and variants") {
  adapted_from_wire_calls = 0;

  constexpr std::string_view incomplete = R"({
    "count": 1,
    "direct": {"value": 2},
    "opt_leaf": {"label": "opt"},
    "boxed_leaf": {"value": 3},
    "wrapped": {"label": "wrap"},
    "adapted": {"x": 4},
    "list": [{"value": 1, "label": "ok"}, {"value": 2}],
    "fixed": [{"label": "a"}, {"value": 5, "label": "b"}],
    "by_key": {"k.1": {"value": 6}},
    "pair": [9, {"label": "t"}],
    "shape": {"type": "circle"},
    "choice": {"value": 8}
  })";

  const Lines expected{
      "missing_member $.direct.label is a required member",
      "missing_member $.opt_leaf.value is a required member",
      "missing_member $.boxed_leaf.label is a required member",
      "missing_member $.wrapped.value is a required member",
      "missing_member $.adapted.y is a required member",
      "missing_member $.list[1].label is a required member",
      "missing_member $.fixed[0].value is a required member",
      "missing_member $.by_key[\"k.1\"].label is a required member",
      "missing_member $.pair[1].value is a required member",
      "missing_member $.shape.radius is a required member",
      "missing_member $.choice.label is a required member",
  };
  check_all_sources_fail<NestedModel>(incomplete, strict_members, expected);
  // Adapter::from_wire must not run when wire_type failed presence checks.
  CHECK(adapted_from_wire_calls == 0);

  // Verify structured paths and json_pointer on nested failures.
  const auto failed = schemacpp::decode<NestedModel>(incomplete, strict_members);
  REQUIRE_FALSE(failed);
  REQUIRE(failed.error().issues.size() == expected.size());
  for (const auto& issue : failed.error().issues) {
    CHECK(issue.kind == IssueKind::missing_member);
    CHECK(issue.reason == "is a required member");
    CHECK_FALSE(issue.from_default);
  }
  CHECK(failed.error().issues[5].path ==
        std::vector<PathSegment>{std::string{"list"}, std::size_t{1},
                                 std::string{"label"}});
  CHECK(schemacpp::json_pointer(failed.error().issues[5].path) == "/list/1/label");
  CHECK(schemacpp::json_pointer(failed.error().issues[7].path) == "/by_key/k.1/label");
  CHECK(schemacpp::json_pointer(failed.error().issues[8].path) == "/pair/1/value");
  CHECK(schemacpp::json_pointer(failed.error().issues[9].path) == "/shape/radius");

  // Complete payload succeeds across text, Json, and JsonView.
  constexpr std::string_view complete = R"({
    "count": 1,
    "direct": {"value": 2, "label": "d"},
    "opt_leaf": null,
    "boxed_leaf": {"value": 3, "label": "b"},
    "wrapped": {"value": 4, "label": "w"},
    "adapted": {"x": 4, "y": 6},
    "list": [{"value": 1, "label": "l0"}, {"value": 2, "label": "l1"}],
    "fixed": [{"value": 5, "label": "f0"}, {"value": 6, "label": "f1"}],
    "by_key": {"k.1": {"value": 7, "label": "m"}},
    "pair": [9, {"value": 8, "label": "p"}],
    "shape": {"type": "square", "side": 3.5},
    "choice": {"value": 10, "label": "c"}
  })";

  adapted_from_wire_calls = 0;
  const auto decoded = decode_all_sources_ok<NestedModel>(complete, strict_members);
  CHECK(adapted_from_wire_calls == 3); // once per decode (text, Json, JsonView)
  CHECK(decoded.count == 1);
  CHECK_FALSE(decoded.opt_leaf.has_value());
  CHECK(decoded.adapted == AdaptedPoint{10});
  CHECK(decoded.shape == Shape{Square{.side = 3.5}});
  CHECK(decoded.choice == KindChoice{Leaf{.value = 10, .label = "c"}});
}

TEST_CASE("require_all_members covers default_tag variants, recursive indirect nodes, "
          "and coerced structures") {
  // Tagged variant with default_tag still selects the default alternative when
  // untagged, and enforces presence of that alternative's declared wire members.
  check_all_sources_fail<Note>("{}", strict_members,
                               Lines{"missing_member $.text is a required member"});
  const auto note = decode_all_sources_ok<Note>(R"({"text":"ok"})", strict_members);
  CHECK(note == Note{PlainNote{.text = "ok"}});

  // Recursive std::optional<std::indirect<Node>> enforces presence at every level.
  check_all_sources_fail<RecursiveNode>(
      R"({"id":1,"next":{"id":2}})", strict_members,
      Lines{"missing_member $.next.next is a required member"});
  const auto chain = decode_all_sources_ok<RecursiveNode>(
      R"({"id":1,"next":{"id":2,"next":null}})", strict_members);
  REQUIRE(chain.next.has_value());
  CHECK((*chain.next)->id == 2);
  CHECK_FALSE((*chain.next)->next.has_value());

  // Coerced JSON objects inside strings also enforce require_all_members.
  constexpr DecodeOptions coerced_strict{.coerce_structures = true,
                                         .require_all_members = true};
  check_all_sources_fail<Leaf>(R"("{}")", coerced_strict,
                               Lines{"missing_member $.value is a required member",
                                     "missing_member $.label is a required member"});
}

// ---- Aliases, renames, non-wire members, flatten, optionals ------------------

TEST_CASE("require_all_members handles aliases, rename_all, skip, extra, and flatten") {
  // Accepted aliases satisfy presence.
  const auto via_aliases = decode_all_sources_ok<AliasedAndRenamed>(
      R"({"old_count":3,"lbl":"alias"})", strict_members);
  CHECK(via_aliases.count == 3);
  CHECK(via_aliases.label == "alias");

  // Absent aliased members report their canonical wire key.
  check_all_sources_fail<AliasedAndRenamed>(
      "{}", strict_members,
      Lines{"missing_member $.count is a required member",
            "missing_member $.wire_label is a required member"});

  // Conflicting aliases still report conflicting_member without a duplicate
  // missing_member.
  check_all_sources_fail<AliasedAndRenamed>(
      R"({"count":1,"old_count":2,"wire_label":"ok"})", strict_members,
      Lines{"conflicting_member $.old_count cannot be supplied with \"count\" because "
            "both name the same field"});

  // rename_all reports the renamed wire keys.
  check_all_sources_fail<CamelConfig>(
      "{}", strict_members,
      Lines{"missing_member $.maxRetries is a required member",
            "missing_member $.baseUrl is a required member"});

  // Non-wire members (skip and extra) are not required; extra values that are
  // aggregates still recursively require their own wire members.
  const auto only_wire =
      decode_all_sources_ok<NonWireModel>(R"({"visible":9})", strict_members);
  CHECK(only_wire.hidden == 42);
  CHECK(only_wire.visible == 9);
  CHECK(only_wire.extensions.empty());

  check_all_sources_fail<NonWireModel>(
      "{}", strict_members, Lines{"missing_member $.visible is a required member"});
  check_all_sources_fail<NonWireModel>(
      R"({"visible":1,"extra_leaf":{"value":5}})", strict_members,
      Lines{"missing_member $.extra_leaf.label is a required member"});
  const auto with_extra = decode_all_sources_ok<NonWireModel>(
      R"({"visible":1,"extra_leaf":{"value":5,"label":"ok"}})", strict_members);
  REQUIRE(with_extra.extensions.contains("extra_leaf"));
  CHECK(with_extra.extensions.at("extra_leaf") == Leaf{.value = 5, .label = "ok"});

  // Flattened structs' wire members are required (even when the flattened
  // member has a default initializer), while skipped members inside them are not.
  check_all_sources_fail<FlattenedHost>(
      "{}", strict_members,
      Lines{"missing_member $.query is a required member",
            "missing_member $.page is a required member",
            "missing_member $.cursor is a required member"});
  const auto flat_ok = decode_all_sources_ok<FlattenedHost>(
      R"({"query":"q","page":3,"cursor":"c3"})", strict_members);
  CHECK(flat_ok.query == "q");
  CHECK(flat_ok.paging.internal == 9);
  CHECK(flat_ok.paging.page == 3);
  CHECK(flat_ok.paging.cursor == "c3");
}

TEST_CASE("require_all_members requires optional and skip_null keys while accepting "
          "explicit null") {
  check_all_sources_fail<OptionalModes>(
      "{}", strict_members,
      Lines{"missing_member $.plain_empty is a required member",
            "missing_member $.plain_init is a required member",
            "missing_member $.skipped_empty is a required member",
            "missing_member $.skipped_init is a required member",
            "missing_member $.skipped_object is a required member"});

  const auto explicit_nulls = decode_all_sources_ok<OptionalModes>(
      R"({"plain_empty":null,"plain_init":null,"skipped_empty":null,)"
      R"("skipped_init":null,"skipped_object":null})",
      strict_members);
  CHECK_FALSE(explicit_nulls.plain_empty.has_value());
  CHECK_FALSE(explicit_nulls.plain_init.has_value());
  CHECK_FALSE(explicit_nulls.skipped_empty.has_value());
  CHECK_FALSE(explicit_nulls.skipped_init.has_value());
  CHECK_FALSE(explicit_nulls.skipped_object.has_value());

  check_all_sources_fail<OptionalModes>(
      R"({"plain_empty":1,"plain_init":2,"skipped_empty":3,)"
      R"("skipped_init":4,"skipped_object":{"value":5}})",
      strict_members,
      Lines{"missing_member $.skipped_object.label is a required member"});

  check_all_sources_fail<ClassSkipNull>(
      "{}", strict_members,
      Lines{"missing_member $.a is a required member",
            "missing_member $.b is a required member"});
  const auto class_nulls =
      decode_all_sources_ok<ClassSkipNull>(R"({"a":null,"b":null})", strict_members);
  CHECK_FALSE(class_nulls.a.has_value());
  CHECK_FALSE(class_nulls.b.has_value());
}

// ---- default_on_error and validate_defaults interactions ---------------------

TEST_CASE("require_all_members distinguishes absent keys from supplied invalid values "
          "under default_on_error and validate_defaults") {
  // 1. Absent keys fail immediately with missing_member, never invoke on_recovery,
  // and never reach validate_defaults (even for invalid initializers).
  constexpr DecodeOptions strict_and_validate{.validate_defaults = true,
                                              .require_all_members = true};
  int recovery_calls = 0;
  const auto missing = schemacpp::decode<RecoverableConfig>(
      "{}", strict_and_validate, [&](const schemacpp::Error&) { ++recovery_calls; });
  REQUIRE_FALSE(missing);
  CHECK(recovery_calls == 0);
  CHECK(issue_lines(missing.error()) ==
        Lines{"missing_member $.good_default is a required member",
              "missing_member $.bad_default is a required member",
              "missing_member $.skipped_opt is a required member",
              "missing_member $.limit is a required member"});
  for (const auto& issue : missing.error().issues) {
    CHECK_FALSE(issue.from_default);
  }
  CHECK_FALSE(missing.error().model_message.empty());

  // Class-level default_on_error also requires keys when absent.
  check_all_sources_fail<ClassRecoverable>(
      "{}", strict_members,
      Lines{"missing_member $.count is a required member",
            "missing_member $.tag_name is a required member"});

  // 2. Supplied bad values STILL fall back, invoke on_recovery once per field,
  // and succeed when validate_defaults is false (including via alias).
  std::vector<std::string> recovered{};
  const auto recovered_ok = schemacpp::decode<RecoverableConfig>(
      R"({"good_default":99,"bad_default":99,"skipped_opt":"bad","old_limit":999})",
      strict_members,
      [&](const schemacpp::Error& error) { recovered.push_back(error.model_message); });
  REQUIRE(recovered_ok);
  CHECK(recovered_ok->good_default == 5);
  CHECK(recovered_ok->bad_default == 0);
  CHECK_FALSE(recovered_ok->skipped_opt.has_value());
  CHECK(recovered_ok->limit == 20);
  CHECK(recovered ==
        Lines{"$.good_default must be at most 10", "$.bad_default must be at most 10",
              "$.skipped_opt must be an integer", "$.old_limit must be at most 100"});

  // 3. Supplied bad values with validate_defaults = true invoke on_recovery once
  // and then validate the recovered defaults.
  recovered.clear();
  const auto bad_recovered_default = schemacpp::decode<RecoverableConfig>(
      R"({"good_default":99,"bad_default":99,"skipped_opt":"bad","limit":999})",
      strict_and_validate,
      [&](const schemacpp::Error& error) { recovered.push_back(error.model_message); });
  REQUIRE_FALSE(bad_recovered_default);
  CHECK(recovered.size() == 4U);
  REQUIRE(bad_recovered_default.error().issues.size() == 1U);
  CHECK(bad_recovered_default.error().issues[0].kind == IssueKind::violated_constraint);
  CHECK(bad_recovered_default.error().issues[0].from_default);
  CHECK(schemacpp::json_path(bad_recovered_default.error().issues[0].path) ==
        "$.bad_default");
  CHECK(bad_recovered_default.error().message ==
        "default $.bad_default must be at least 1");
  CHECK(bad_recovered_default.error().model_message.empty());
}

TEST_CASE("require_all_members handles nested default_on_error and preserves relaxed "
          "validate_defaults behavior") {
  // Absent outer key fails without recovery; supplied outer key with missing
  // nested member recovers to the outer default.
  int recovery_calls = 0;
  const auto absent_outer = schemacpp::decode<NestedRecoverable>(
      "{}", strict_members, [&](const schemacpp::Error&) { ++recovery_calls; });
  REQUIRE_FALSE(absent_outer);
  CHECK(recovery_calls == 0);
  CHECK(issue_lines(absent_outer.error()) ==
        Lines{"missing_member $.child is a required member"});

  std::vector<std::string> recovered{};
  const auto incomplete_inner = schemacpp::decode<NestedRecoverable>(
      R"({"child":{"value":1}})", strict_members,
      [&](const schemacpp::Error& error) { recovered.push_back(error.model_message); });
  REQUIRE(incomplete_inner);
  CHECK(incomplete_inner->child == Leaf{.value = 11, .label = "fallback"});
  CHECK(recovered == Lines{"$.child.label is a required member"});

  // With require_all_members = false, validate_defaults checks omitted defaults
  // as before.
  const auto relaxed_validate =
      schemacpp::decode<RecoverableConfig>("{}", {.validate_defaults = true});
  REQUIRE_FALSE(relaxed_validate);
  REQUIRE(relaxed_validate.error().issues.size() == 1U);
  CHECK(relaxed_validate.error().issues[0].from_default);
  CHECK(relaxed_validate.error().message == "default $.bad_default must be at least 1");
}

// ---- Single-pass callback counts ---------------------------------------------

TEST_CASE("require_all_members runs normalizers, validators, and recovery callbacks "
          "once without a second pass") {
  // All present and valid: every callback runs once.
  g_counts = {};
  const auto ok = schemacpp::decode<Instrumented>(
      R"({"a":" x","b":" y"})", strict_members,
      [&](const schemacpp::Error&) { ++g_counts.recoveries; });
  REQUIRE(ok);
  CHECK(ok->a == "x");
  CHECK(ok->b == "y");
  CHECK(g_counts.normalize_a == 1);
  CHECK(g_counts.normalize_b == 1);
  CHECK(g_counts.check_a == 1);
  CHECK(g_counts.check_b == 1);
  CHECK(g_counts.class_check == 1);
  CHECK(g_counts.recoveries == 0);

  // Absent b: b's normalizer, validator, recovery, and the class validator do not run.
  g_counts = {};
  const auto omitted = schemacpp::decode<Instrumented>(
      R"({"a":" x"})", strict_members,
      [&](const schemacpp::Error&) { ++g_counts.recoveries; });
  REQUIRE_FALSE(omitted);
  CHECK(issue_lines(omitted.error()) ==
        Lines{"missing_member $.b is a required member"});
  CHECK(g_counts.normalize_a == 1);
  CHECK(g_counts.check_a == 1);
  CHECK(g_counts.normalize_b == 0);
  CHECK(g_counts.check_b == 0);
  CHECK(g_counts.class_check == 0);
  CHECK(g_counts.recoveries == 0);

  // Supplied invalid b with validate_defaults = true: b normalizes once, fails check
  // once, recovers once, validates recovered default once, and class validator runs
  // once.
  g_counts = {};
  const auto recovered = schemacpp::decode<Instrumented>(
      R"({"a":" x","b":" "})", {.validate_defaults = true, .require_all_members = true},
      [&](const schemacpp::Error&) { ++g_counts.recoveries; });
  REQUIRE(recovered);
  CHECK(recovered->a == "x");
  CHECK(recovered->b == "b");
  CHECK(g_counts.normalize_a == 1);
  CHECK(g_counts.check_a == 1);
  CHECK(g_counts.normalize_b == 1);
  CHECK(g_counts.check_b == 2); // once for supplied value, once for recovered default
  CHECK(g_counts.class_check == 1);
  CHECK(g_counts.recoveries == 1);
}

// ---- Bound tools and synthesized arguments -----------------------------------

TEST_CASE("require_all_members works with bound tools and avoids duplicate missing "
          "issues on defaulted arguments") {
  const auto strict_join = schemacpp::bind<^^strict_tools::join_parts>(strict_members);
  const auto relaxed_join = schemacpp::bind<^^strict_tools::join_parts>();
  REQUIRE(strict_join.size() == 1U);
  REQUIRE(relaxed_join.size() == 1U);
  // Schemas never change.
  CHECK(strict_join[0].input_schema.text == relaxed_join[0].input_schema.text);

  // Skipping an earlier defaulted argument reports ONE clean missing_member
  // (no duplicate "is required when \"third\" is given").
  const auto skipped_text = strict_join[0].invoke(R"({"first":"1","third":"3"})");
  REQUIRE_FALSE(skipped_text);
  CHECK(skipped_text.error().stage == schemacpp::ErrorStage::arguments);
  CHECK(issue_lines(skipped_text.error()) ==
        Lines{"missing_member $.second is a required member"});

  const auto skipped_view = strict_join[0].invoke(
      *schemacpp::JsonView::parse(R"({"first":"1","third":"3"})"));
  REQUIRE_FALSE(skipped_view);
  CHECK(issue_lines(skipped_view.error()) ==
        Lines{"missing_member $.second is a required member"});

  // Relaxed binding still reports the dependency error.
  const auto relaxed_skipped = relaxed_join[0].invoke(R"({"first":"1","third":"3"})");
  REQUIRE_FALSE(relaxed_skipped);
  CHECK(issue_lines(relaxed_skipped.error()) ==
        Lines{"missing_member $.second is required when \"third\" is given"});

  // Omitting all defaulted arguments reports each once.
  const auto missing_both = strict_join[0].invoke(R"({"first":"1"})");
  REQUIRE_FALSE(missing_both);
  CHECK(issue_lines(missing_both.error()) ==
        Lines{"missing_member $.second is a required member",
              "missing_member $.third is a required member"});

  // Supplying all parameters succeeds for both text and JsonView.
  CHECK(strict_join[0].invoke(R"({"first":"1","second":"2","third":"3"})")->text ==
        R"("123")");
  CHECK(strict_join[0]
            .invoke(*schemacpp::JsonView::parse(
                R"({"first":"1","second":"2","third":"3"})"))
            ->text == R"("123")");

  // Tool with skip_null + default_on_error: absent fails, null succeeds, bad recovers.
  const auto strict_search =
      schemacpp::bind<^^strict_tools::search_items>(strict_members);
  REQUIRE(strict_search.size() == 1U);
  const auto search_missing = strict_search[0].invoke(R"({"query":"cats"})");
  REQUIRE_FALSE(search_missing);
  CHECK(issue_lines(search_missing.error()) ==
        Lines{"missing_member $.limit is a required member"});
  CHECK(strict_search[0].invoke(R"({"query":"cats","limit":null})")->text ==
        R"("cats:default")");
  CHECK(strict_search[0].invoke(R"({"query":"cats","limit":0})")->text ==
        R"("cats:default")");
  CHECK(strict_search[0].invoke(R"({"query":"cats","limit":5})")->text ==
        R"("cats:5")");

  // Lone aggregate tool, toolbox bind, and make_tool forward require_all_members.
  const auto strict_measure =
      schemacpp::bind<^^strict_tools::measure_leaf>(strict_members);
  REQUIRE_FALSE(strict_measure[0].invoke("{}"));
  CHECK(strict_measure[0].invoke(R"({"value":4,"label":"x"})")->text == "4");

  const auto toolbox =
      schemacpp::bind(std::make_shared<StrictToolbox>(), strict_members);
  REQUIRE_FALSE(toolbox[0].invoke("{}"));
  CHECK(toolbox[0].invoke(R"({"delta":5})")->text == "15");

  const auto manual = schemacpp::make_tool<Leaf>(
      "leaf", "Inspect leaf", [](const Leaf& leaf) { return leaf.value; },
      strict_members);
  REQUIRE_FALSE(manual.invoke("{}"));
  CHECK(manual.invoke(R"({"value":9,"label":"ok"})")->text == "9");
}

} // namespace
