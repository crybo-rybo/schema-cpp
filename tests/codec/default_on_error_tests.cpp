// schemacpp::default_on_error: member and class placement, error fallback for
// all decode failure kinds, rollback isolation, absent/null invariance,
// interaction with skip_null, transparent, flatten, DecodeOptions, validators,
// tools, and byte-identical encoding and schemas.

#include "mentions.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using schemacpp::check;
using schemacpp::DecodeOptions;
using schemacpp::default_on_error;
using schemacpp::emit_null;
using schemacpp::fail;
using schemacpp::flatten;
using schemacpp::items;
using schemacpp::length;
using schemacpp::multiple_of;
using schemacpp::range;
using schemacpp::skip_null;
using schemacpp::Status;
using schemacpp::tag;
using schemacpp::transparent;
using schemacpp::validator;

enum class Color : std::uint8_t { red, green, blue };

Status must_be_even(const int& value) {
  return value % 2 == 0 ? Status{}
                        : std::unexpected(schemacpp::Error{
                              .message = "host detail: odd number rejected",
                              .model_message = "must be even",
                          });
}

struct Inner {
  int a = 10;
  int b = 20;

  [[= validator]] Status ordered() const {
    return a <= b ? Status{} : fail("must have a at most b");
  }

  bool operator==(const Inner&) const = default;
};

struct[[= tag{"circle"}]] Circle {
  double radius;
  bool operator==(const Circle&) const = default;
};

struct[[= tag{"square"}]] Square {
  double side;
  bool operator==(const Square&) const = default;
};

using Shape = std::variant<Circle, Square>;

struct DefaultedMembers {
  [[= default_on_error]] int kind_val = 5;
  [[= default_on_error]] std::int16_t small_val = 42;
  [[ = default_on_error, = range{.min = 1, .max = 100} ]] int ranged = 50;
  [[ = default_on_error, = multiple_of{5} ]] int stepped = 15;
  [[ = default_on_error, = length{.min = 2, .max = 5} ]] std::string code = "ok";
  [[ = default_on_error, = items{.min = 1, .max = 3} ]] std::vector<int> list = {1, 2};
  [[ = default_on_error, = check<&must_be_even> ]] int even = 4;
  [[= default_on_error]] Color color = Color::red;
  [[= default_on_error]] Inner nested = {.a = 10, .b = 20};
  [[= default_on_error]] std::array<int, 2> pair = {10, 20};
  [[= default_on_error]] std::map<std::string, int> scores = {{"a", 1}};
  [[= default_on_error]] Shape shape = Circle{.radius = 1.0};
};

struct SkipNullMembers {
  [[ = skip_null, = default_on_error ]] std::optional<int> kind_val;
  [[ = skip_null, = default_on_error ]] std::optional<std::int16_t> small_val;
  [[ = skip_null, = default_on_error, = range{.min = 1, .max = 10} ]] std::optional<int>
      ranged;
  [[ = skip_null, = default_on_error,
     = length{.min = 2, .max = 4} ]] std::optional<std::string>
      code;
  [[ = skip_null, = default_on_error, = check<&must_be_even> ]] std::optional<int> even;
  [[ = skip_null, = default_on_error ]] std::optional<Color> color;
  [[ = skip_null, = default_on_error ]] std::optional<Inner> nested;
  [[ = skip_null, = default_on_error ]] std::optional<std::vector<int>> list;
};

struct OptionalEdgeCases {
  [[ = skip_null, = default_on_error ]] std::optional<int> skipped_with_init = 7;
  [[= default_on_error]] std::optional<int> plain_empty{};
  [[= default_on_error]] std::optional<int> plain_with_init = 7;
  [[= default_on_error]] int non_optional = 5;
};

struct MixedStrict {
  std::string required_name;
  [[ = default_on_error, = check<&must_be_even> ]] int even = 4;
  [[= default_on_error]] std::vector<int> many = {1, 2};
};

struct[[= default_on_error]] ClassLevel {
  std::string required_name;
  std::optional<int> required_opt;
  int count = 10;
  std::optional<int> defaulted_opt{};
  [[= skip_null]] std::optional<std::string> skipped_opt;
  std::vector<int> xs = {7, 8};
};

struct[[ = skip_null, = default_on_error ]] ClassSkipAndDefault {
  std::optional<int> skipped;
  [[= emit_null]] std::optional<int> strict_emitted;
  [[= emit_null]] std::optional<int> defaulted_emitted = 9;
};

struct CheckedInterval {
  int low;
  [[= default_on_error]] int high = 10;

  [[= validator]] Status ordered() const {
    return low <= high ? Status{} : fail("must have low at most high");
  }
};

struct CheckFnInterval;

Status positive_sum(const CheckFnInterval& interval);

struct[[= check<&positive_sum>]] CheckFnInterval {
  int low;
  [[= default_on_error]] int high = 10;
};

Status positive_sum(const CheckFnInterval& interval) {
  return interval.low + interval.high > 0 ? Status{} : fail("must have positive sum");
}

struct[[= transparent]] Port {
  [[= range{.min = 1, .max = 65535}]] std::uint16_t value{};

  [[= validator]] Status non_privileged() const {
    return value >= 1024 ? Status{} : fail("must be at least 1024");
  }

  bool operator==(const Port&) const = default;
};

struct RecoverableServer {
  std::string host;
  [[= default_on_error]] Port port{.value = 8080};
};

struct[[= default_on_error]] FlattenedPage {
  int limit = 25;
  std::string cursor;
};

struct PlainPage {
  int limit = 25;
};

struct OuterWithAnnotatedFlatten {
  std::string query;
  [[= flatten]] FlattenedPage page;
};

struct OuterWithDefaultedFlatten {
  std::string query;
  [[= flatten]] FlattenedPage page = {.limit = 50, .cursor = "start"};
};

struct[[= default_on_error]] OuterDoesNotReachFlattened {
  int outer_val = 1;
  [[= flatten]] PlainPage page;
};

struct NestedInner {
  std::string tag_name;
  [[= default_on_error]] int retries = 3;
  bool operator==(const NestedInner&) const = default;
};

struct NestedOuter {
  [[= default_on_error]] NestedInner inner = {.tag_name = "default", .retries = 9};
};

struct Coercible {
  [[= default_on_error]] int count = 3;
  [[= default_on_error]] std::vector<int> ports = {80, 443};
};

struct WithoutAnnotation {
  std::string name;
  [[= range{.min = 1, .max = 10}]] int count = 5;
  [[= skip_null]] std::optional<std::string> label;
  schemacpp::Json raw = {.text = "{}"};
};

struct[[= default_on_error]] WithClassAnnotation {
  std::string name;
  [[= range{.min = 1, .max = 10}]] int count = 5;
  [[= skip_null]] std::optional<std::string> label;
  schemacpp::Json raw = {.text = "{}"};
};

struct WithMemberAnnotation {
  std::string name;
  [[ = default_on_error, = range{.min = 1, .max = 10} ]] int count = 5;
  [[ = skip_null, = default_on_error ]] std::optional<std::string> label;
  [[= default_on_error]] schemacpp::Json raw = {.text = "{}"};
};

struct RequiredMemberFallback {
  [[= default_on_error]] int port;
};

struct RequiredOptionalFallback {
  [[= default_on_error]] std::optional<int> port;
};

struct[[= skip_null]] EmitNullOptionalFallback {
  [[ = emit_null, = default_on_error ]] std::optional<int> port;
};

struct DuplicateMemberFallback {
  [[ = default_on_error, = default_on_error ]] int port = 8080;
};

struct[[ = default_on_error, = default_on_error ]] DuplicateClassFallback {
  int port = 8080;
};

enum class[[= default_on_error]] FallbackEnum : std::uint8_t { red, blue };

struct FlattenFallbackHost {
  [[ = flatten, = default_on_error ]] PlainPage page{};
};

struct[[ = transparent, = default_on_error ]] TransparentClassFallback {
  int value = 8080;
};

struct[[= transparent]] TransparentMemberFallback {
  [[= default_on_error]] int value = 8080;
};

} // namespace

namespace invalid_default_on_error_tools {

[[ = schemacpp::tool{"Search"}, =
   default_on_error ]] inline int fallback_tool(int limit) {
  return limit;
}

[[= schemacpp::tool{"Search"}]] inline int
    fallback_defaulted_param([[= default_on_error]] int limit = 10) {
  return limit;
}

[[= schemacpp::tool{"Search"}]] inline int fallback_required_param([[=
    default_on_error]] int limit) {
  return limit;
}

} // namespace invalid_default_on_error_tools

namespace {} // namespace

namespace default_on_error_tools {

[[= schemacpp::tool{"Search items"}]] inline std::string search(
    std::string query,
    [[ = skip_null, = default_on_error, = range{.min = 1} ]] std::optional<int> limit) {
  return query + ":" + (limit ? std::to_string(*limit) : "default");
}

} // namespace default_on_error_tools

namespace {

TEST_CASE("default_on_error keeps defaulted member values on every failure kind") {
  const auto decoded = schemacpp::decode<DefaultedMembers>(R"({
    "kind_val": "not-an-int",
    "small_val": 70000,
    "ranged": 500,
    "stepped": 7,
    "code": "x",
    "list": [3, "bad"],
    "even": 3,
    "color": "purple",
    "nested": {"a": 99, "b": "bad"},
    "pair": [99, "bad"],
    "scores": {"b": 2, "c": "bad"},
    "shape": {"type": "triangle"}
  })");

  REQUIRE(decoded.has_value());
  CHECK(decoded->kind_val == 5);
  CHECK(decoded->small_val == 42);
  CHECK(decoded->ranged == 50);
  CHECK(decoded->stepped == 15);
  CHECK(decoded->code == "ok");
  CHECK(decoded->list == std::vector<int>{1, 2});
  CHECK(decoded->even == 4);
  CHECK(decoded->color == Color::red);
  CHECK(decoded->nested == Inner{.a = 10, .b = 20});
  CHECK(decoded->pair == std::array<int, 2>{10, 20});
  CHECK(decoded->scores == std::map<std::string, int>{{"a", 1}});
  CHECK(decoded->shape == Shape{Circle{.radius = 1.0}});
}

TEST_CASE("default_on_error keeps defaults on nested validator, size, and tag errors") {
  const auto decoded = schemacpp::decode<DefaultedMembers>(R"({
    "list": [1, 2, 3, 4],
    "nested": {"a": 100, "b": 5},
    "pair": [1, 2, 3],
    "shape": {"radius": 5.0}
  })");

  REQUIRE(decoded.has_value());
  CHECK(decoded->list == std::vector<int>{1, 2});
  CHECK(decoded->nested == Inner{.a = 10, .b = 20});
  CHECK(decoded->pair == std::array<int, 2>{10, 20});
  CHECK(decoded->shape == Shape{Circle{.radius = 1.0}});

  const auto valid = schemacpp::decode<DefaultedMembers>(R"({
    "kind_val": 9,
    "small_val": -12,
    "ranged": 1,
    "stepped": 25,
    "code": "abc",
    "list": [9],
    "even": 8,
    "color": "blue",
    "nested": {"a": 1, "b": 2},
    "pair": [3, 4],
    "scores": {"k": 7},
    "shape": {"type": "square", "side": 4.0}
  })");

  REQUIRE(valid.has_value());
  CHECK(valid->kind_val == 9);
  CHECK(valid->small_val == -12);
  CHECK(valid->ranged == 1);
  CHECK(valid->stepped == 25);
  CHECK(valid->code == "abc");
  CHECK(valid->list == std::vector<int>{9});
  CHECK(valid->even == 8);
  CHECK(valid->color == Color::blue);
  CHECK(valid->nested == Inner{.a = 1, .b = 2});
  CHECK(valid->pair == std::array<int, 2>{3, 4});
  CHECK(valid->scores == std::map<std::string, int>{{"k", 7}});
  CHECK(valid->shape == Shape{Square{.side = 4.0}});
}

TEST_CASE(
    "default_on_error keeps skip_null optionals disengaged on every failure kind") {
  const auto decoded = schemacpp::decode<SkipNullMembers>(R"({
    "kind_val": true,
    "small_val": 99999,
    "ranged": 0,
    "code": "toolong",
    "even": 7,
    "color": "orange",
    "nested": {"a": 50, "b": 10},
    "list": [1, "bad"]
  })");

  REQUIRE(decoded.has_value());
  CHECK_FALSE(decoded->kind_val.has_value());
  CHECK_FALSE(decoded->small_val.has_value());
  CHECK_FALSE(decoded->ranged.has_value());
  CHECK_FALSE(decoded->code.has_value());
  CHECK_FALSE(decoded->even.has_value());
  CHECK_FALSE(decoded->color.has_value());
  CHECK_FALSE(decoded->nested.has_value());
  CHECK_FALSE(decoded->list.has_value());

  const auto valid = schemacpp::decode<SkipNullMembers>(R"({
    "kind_val": 11,
    "small_val": 7,
    "ranged": 5,
    "code": "hi",
    "even": 6,
    "color": "green",
    "nested": {"a": 1, "b": 3},
    "list": [4, 5]
  })");

  REQUIRE(valid.has_value());
  CHECK(valid->kind_val == 11);
  CHECK(valid->small_val == 7);
  CHECK(valid->ranged == 5);
  CHECK(valid->code == "hi");
  CHECK(valid->even == 6);
  CHECK(valid->color == Color::green);
  CHECK(valid->nested == Inner{.a = 1, .b = 3});
  CHECK(valid->list == std::vector<int>{4, 5});
}

TEST_CASE("default_on_error preserves absent and null semantics") {
  const auto absent = schemacpp::decode<OptionalEdgeCases>(R"({})");
  REQUIRE(absent.has_value());
  CHECK_FALSE(absent->skipped_with_init.has_value());
  CHECK_FALSE(absent->plain_empty.has_value());
  CHECK(absent->plain_with_init == 7);
  CHECK(absent->non_optional == 5);

  const auto nulls = schemacpp::decode<OptionalEdgeCases>(R"({
    "skipped_with_init": null,
    "plain_empty": null,
    "plain_with_init": null,
    "non_optional": null
  })");
  REQUIRE(nulls.has_value());
  CHECK_FALSE(nulls->skipped_with_init.has_value());
  CHECK_FALSE(nulls->plain_empty.has_value());
  CHECK_FALSE(nulls->plain_with_init.has_value());
  CHECK(nulls->non_optional == 5);

  const auto bad = schemacpp::decode<OptionalEdgeCases>(R"({
    "skipped_with_init": "bad",
    "plain_empty": "bad",
    "plain_with_init": "bad",
    "non_optional": "bad"
  })");
  REQUIRE(bad.has_value());
  CHECK_FALSE(bad->skipped_with_init.has_value());
  CHECK_FALSE(bad->plain_empty.has_value());
  CHECK(bad->plain_with_init == 7);
  CHECK(bad->non_optional == 5);
}

TEST_CASE("a patch keeps explicit nulls and rejects invalid nested replacements") {
  using Update = schemacpp::patch_t<SkipNullMembers>;
  CHECK_FALSE(schemacpp::decode<Update>(R"({"nested":{"a":21}})"));
  const auto change = schemacpp::decode<Update>(R"({"list":null,"nested":{"a":1}})");
  REQUIRE(change);
  CHECK(schemacpp::encode(*change)->text == R"({"list":null,"nested":{"a":1,"b":20}})");
}

TEST_CASE("required members beside default_on_error still fail cleanly without leaks") {
  for (const auto count :
       {schemacpp::max_issues - 1, schemacpp::max_issues, schemacpp::max_issues + 1}) {
    INFO(count << " invalid elements");
    std::string big_bad = R"({"required_name":123,"even":3,"many":[)";
    for (std::size_t index = 0; index < count; ++index) {
      if (index != 0) {
        big_bad.push_back(',');
      }
      big_bad.append(R"("bad")");
    }
    big_bad.append("]}");

    std::vector<schemacpp::Error> recovered{};
    const auto result =
        schemacpp::decode<MixedStrict>(big_bad, {}, [&](const schemacpp::Error& error) {
          recovered.push_back(error);
        });
    REQUIRE(recovered.size() == 2U);
    const auto& even = recovered.front();
    REQUIRE(even.issues.size() == 1U);
    CHECK(schemacpp::json_path(even.issues.front().path) == "$.even");
    CHECK(even.issues.front().reason == "must be even");
    CHECK(even.message == "$.even host detail: odd number rejected");
    CHECK(even.model_message == "$.even must be even");

    const auto& many = recovered.back();
    REQUIRE(many.issues.size() == std::min(count, schemacpp::max_issues));
    CHECK(many.truncated == (count > schemacpp::max_issues));
    CHECK_FALSE(even.truncated);
    CHECK(schemacpp::json_path(many.issues.back().path) ==
          "$.many[" + std::to_string(many.issues.size() - 1) + "]");
    CHECK(many.message.ends_with(
              "\nfurther issues past the first 64 were not reported") ==
          (count > schemacpp::max_issues));
    CHECK(many.model_message == many.message);

    REQUIRE_FALSE(result.has_value());
    CHECK_FALSE(result.error().truncated);
    REQUIRE(result.error().issues.size() == 1U);
    CHECK(result.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
    CHECK(schemacpp::json_path(result.error().issues[0].path) == "$.required_name");
    CHECK(result.error().message == "$.required_name must be a string");
    CHECK(result.error().model_message == "$.required_name must be a string");
  }

  const auto missing = schemacpp::decode<MixedStrict>(R"({"even":"bad"})");
  REQUIRE_FALSE(missing.has_value());
  REQUIRE(missing.error().issues.size() == 1U);
  CHECK(missing.error().issues[0].kind == schemacpp::IssueKind::missing_member);
  CHECK(schemacpp::json_path(missing.error().issues[0].path) == "$.required_name");
}

TEST_CASE("nested recovery keeps host reasons indexed within each report") {
  struct Child {
    [[= check<&must_be_even>]] int first;
    [[ = default_on_error, = check<&must_be_even> ]] int middle = 4;
    [[= check<&must_be_even>]] int last;
  };
  struct Parent {
    [[= check<&must_be_even>]] int before;
    [[= default_on_error]] Child child{};
    [[= check<&must_be_even>]] int after;
  };
  std::vector<schemacpp::Error> reports;
  const auto answer = schemacpp::decode<Parent>(
      R"({"before":1,"child":{"first":3,"middle":5,"last":7},"after":9})", {},
      [&](const schemacpp::Error& error) { reports.push_back(error); });
  REQUIRE_FALSE(answer);
  REQUIRE(reports.size() == 2);
  CHECK(reports[0].model_message == "$.child.middle must be even");
  CHECK(reports[1].model_message ==
        "$.child.first must be even\n$.child.last must be even");
  CHECK(answer.error().model_message == "$.before must be even\n$.after must be even");
  for (const auto* report : std::array<const schemacpp::Error*, 3>{
           &reports[0], &reports[1], &answer.error()}) {
    CHECK_FALSE(report->truncated);
    CHECK_FALSE(report->message.contains("must be even"));
    CHECK(report->message.contains("host detail"));
  }
}

TEST_CASE("class-level default_on_error covers optional members and keeps required "
          "members strict") {
  const auto ok = schemacpp::decode<ClassLevel>(R"({
    "required_name": "ada",
    "required_opt": null,
    "count": "bad",
    "defaulted_opt": "bad",
    "skipped_opt": 123,
    "xs": [1, "bad"]
  })");
  REQUIRE(ok.has_value());
  CHECK(ok->required_name == "ada");
  CHECK_FALSE(ok->required_opt.has_value());
  CHECK(ok->count == 10);
  CHECK_FALSE(ok->defaulted_opt.has_value());
  CHECK_FALSE(ok->skipped_opt.has_value());
  CHECK(ok->xs == std::vector<int>{7, 8});

  const auto bad_req = schemacpp::decode<ClassLevel>(R"({
    "required_name": 42,
    "required_opt": "bad",
    "count": "bad"
  })");
  REQUIRE_FALSE(bad_req.has_value());
  REQUIRE(bad_req.error().issues.size() == 2U);
  CHECK(schemacpp::json_path(bad_req.error().issues[0].path) == "$.required_name");
  CHECK(schemacpp::json_path(bad_req.error().issues[1].path) == "$.required_opt");

  const auto combo = schemacpp::decode<ClassSkipAndDefault>(R"({
    "skipped": "bad",
    "strict_emitted": 1,
    "defaulted_emitted": "bad"
  })");
  REQUIRE(combo.has_value());
  CHECK_FALSE(combo->skipped.has_value());
  CHECK(combo->strict_emitted == 1);
  CHECK(combo->defaulted_emitted == 9);

  const auto strict_fail = schemacpp::decode<ClassSkipAndDefault>(R"({
    "skipped": "bad",
    "strict_emitted": "bad"
  })");
  REQUIRE_FALSE(strict_fail.has_value());
  REQUIRE(strict_fail.error().issues.size() == 1U);
  CHECK(schemacpp::json_path(strict_fail.error().issues[0].path) == "$.strict_emitted");
}

TEST_CASE("enclosing class validators run with defaulted values") {
  const auto pass = schemacpp::decode<CheckedInterval>(R"({"low":5,"high":"bad"})");
  REQUIRE(pass.has_value());
  CHECK(pass->low == 5);
  CHECK(pass->high == 10);

  const auto fail_member_val =
      schemacpp::decode<CheckedInterval>(R"({"low":20,"high":"bad"})");
  REQUIRE_FALSE(fail_member_val.has_value());
  REQUIRE(fail_member_val.error().issues.size() == 1U);
  CHECK(fail_member_val.error().issues[0].kind == schemacpp::IssueKind::failed_check);
  CHECK(fail_member_val.error().message == "$ must have low at most high");

  const auto fail_check_fn =
      schemacpp::decode<CheckFnInterval>(R"({"low":-20,"high":"bad"})");
  REQUIRE_FALSE(fail_check_fn.has_value());
  REQUIRE(fail_check_fn.error().issues.size() == 1U);
  CHECK(fail_check_fn.error().message == "$ must have positive sum");
}

TEST_CASE("default_on_error interacts with transparent, flatten, nesting, coercion, "
          "and tools") {
  const auto bad_port =
      schemacpp::decode<RecoverableServer>(R"({"host":"a","port":80})");
  REQUIRE(bad_port.has_value());
  CHECK(bad_port->port == Port{.value = 8080});

  const auto bad_port_kind =
      schemacpp::decode<RecoverableServer>(R"({"host":"a","port":"http"})");
  REQUIRE(bad_port_kind.has_value());
  CHECK(bad_port_kind->port == Port{.value = 8080});

  const auto good_port =
      schemacpp::decode<RecoverableServer>(R"({"host":"a","port":9000})");
  REQUIRE(good_port.has_value());
  CHECK(good_port->port == Port{.value = 9000});

  const auto flat_ok = schemacpp::decode<OuterWithAnnotatedFlatten>(
      R"({"query":"q","limit":"bad","cursor":"c1"})");
  REQUIRE(flat_ok.has_value());
  CHECK(flat_ok->page.limit == 25);
  CHECK(flat_ok->page.cursor == "c1");

  const auto flat_strict_cursor = schemacpp::decode<OuterWithAnnotatedFlatten>(
      R"({"query":"q","limit":"bad","cursor":99})");
  REQUIRE_FALSE(flat_strict_cursor.has_value());
  REQUIRE(flat_strict_cursor.error().issues.size() == 1U);
  CHECK(schemacpp::json_path(flat_strict_cursor.error().issues[0].path) == "$.cursor");

  const auto flat_init = schemacpp::decode<OuterWithDefaultedFlatten>(
      R"({"query":"q","limit":"bad","cursor":99})");
  REQUIRE(flat_init.has_value());
  CHECK(flat_init->page.limit == 50);
  CHECK(flat_init->page.cursor == "start");

  const auto flat_no_reach = schemacpp::decode<OuterDoesNotReachFlattened>(
      R"({"outer_val":"bad","limit":"bad"})");
  REQUIRE_FALSE(flat_no_reach.has_value());
  REQUIRE(flat_no_reach.error().issues.size() == 1U);
  CHECK(schemacpp::json_path(flat_no_reach.error().issues[0].path) == "$.limit");

  const auto inner_fallback =
      schemacpp::decode<NestedOuter>(R"({"inner":{"tag_name":"ok","retries":"bad"}})");
  REQUIRE(inner_fallback.has_value());
  CHECK(inner_fallback->inner == NestedInner{.tag_name = "ok", .retries = 3});

  const auto outer_fallback =
      schemacpp::decode<NestedOuter>(R"({"inner":{"tag_name":123,"retries":5}})");
  REQUIRE(outer_fallback.has_value());
  CHECK(outer_fallback->inner == NestedInner{.tag_name = "default", .retries = 9});
}

TEST_CASE("default_on_error works with DecodeOptions and skip_null tool parameters") {
  constexpr DecodeOptions both{.coerce_scalars = true, .coerce_structures = true};
  const auto coerced =
      schemacpp::decode<Coercible>(R"({"count":"12","ports":"[8080,8443]"})", both);
  REQUIRE(coerced.has_value());
  CHECK(coerced->count == 12);
  CHECK(coerced->ports == std::vector<int>{8080, 8443});

  const auto uncoercible = schemacpp::decode<Coercible>(
      R"({"count":"twelve","ports":"[8080,\"bad\"]"})", both);
  REQUIRE(uncoercible.has_value());
  CHECK(uncoercible->count == 3);
  CHECK(uncoercible->ports == std::vector<int>{80, 443});

  const auto tools = schemacpp::bind<^^default_on_error_tools>();
  REQUIRE(tools.size() == 1U);
  const auto fallback = tools[0].invoke(R"({"query":"cats","limit":0})");
  REQUIRE(fallback.has_value());
  CHECK(fallback->text == R"("cats:default")");

  const auto valid = tools[0].invoke(R"({"query":"cats","limit":5})");
  REQUIRE(valid.has_value());
  CHECK(valid->text == R"("cats:5")");
}

TEST_CASE("default_on_error does not change encoding or generated schemas") {
  CHECK(schemacpp::schema_v<WithClassAnnotation> ==
        schemacpp::schema_v<WithoutAnnotation>);
  CHECK(schemacpp::schema_v<WithMemberAnnotation> ==
        schemacpp::schema_v<WithoutAnnotation>);
  CHECK(schemacpp::input_schema_v<WithClassAnnotation> ==
        schemacpp::input_schema_v<WithoutAnnotation>);
  CHECK(schemacpp::input_schema_v<WithMemberAnnotation> ==
        schemacpp::input_schema_v<WithoutAnnotation>);
  CHECK(schemacpp::keys_v<WithClassAnnotation> == schemacpp::keys_v<WithoutAnnotation>);
  CHECK(schemacpp::keys_v<WithMemberAnnotation> ==
        schemacpp::keys_v<WithoutAnnotation>);
  CHECK(schemacpp::declaration_order_v<WithClassAnnotation> ==
        schemacpp::declaration_order_v<WithoutAnnotation>);
  CHECK(schemacpp::declaration_order_v<WithMemberAnnotation> ==
        schemacpp::declaration_order_v<WithoutAnnotation>);

  REQUIRE(schemacpp::fields_v<WithClassAnnotation>.size() ==
          schemacpp::fields_v<WithoutAnnotation>.size());
  for (std::size_t index = 0; index < schemacpp::fields_v<WithoutAnnotation>.size();
       ++index) {
    const auto& plain = schemacpp::fields_v<WithoutAnnotation>[index];
    const auto& cls = schemacpp::fields_v<WithClassAnnotation>[index];
    const auto& mem = schemacpp::fields_v<WithMemberAnnotation>[index];
    CHECK(cls.key == plain.key);
    CHECK(cls.description == plain.description);
    CHECK(cls.required == plain.required);
    CHECK(cls.schema == plain.schema);
    CHECK(mem.key == plain.key);
    CHECK(mem.description == plain.description);
    CHECK(mem.required == plain.required);
    CHECK(mem.schema == plain.schema);
  }

  const WithoutAnnotation a{
      .name = "x", .count = 7, .label = "hi", .raw = {R"({ "b":1,"a":2 })"}};
  const WithClassAnnotation b{
      .name = "x", .count = 7, .label = "hi", .raw = {R"({ "b":1,"a":2 })"}};
  const WithMemberAnnotation c{
      .name = "x", .count = 7, .label = "hi", .raw = {R"({ "b":1,"a":2 })"}};

  CHECK(schemacpp::encode(b)->text == schemacpp::encode(a)->text);
  CHECK(schemacpp::encode(c)->text == schemacpp::encode(a)->text);
  CHECK(schemacpp::encode_verbatim(b)->text == schemacpp::encode_verbatim(a)->text);
  CHECK(schemacpp::encode_verbatim(c)->text == schemacpp::encode_verbatim(a)->text);
}

} // namespace

static_assert(mentions(schemacpp::decodable_diagnostic<RequiredMemberFallback>(),
                       "is required on input, so schemacpp::default_on_error does "
                       "not apply to it"));
static_assert(mentions(schemacpp::decodable_diagnostic<RequiredOptionalFallback>(),
                       "is required on input, so schemacpp::default_on_error does "
                       "not apply to it"));
static_assert(mentions(schemacpp::decodable_diagnostic<EmitNullOptionalFallback>(),
                       "is required on input, so schemacpp::default_on_error does "
                       "not apply to it"));
static_assert(mentions(schemacpp::decodable_diagnostic<DuplicateMemberFallback>(),
                       "has more than one schemacpp::default_on_error annotation"));
static_assert(mentions(schemacpp::decodable_diagnostic<DuplicateClassFallback>(),
                       "has more than one schemacpp::default_on_error annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<FallbackEnum>(),
                       "carries schemacpp::default_on_error_t, which does not apply "
                       "to enums"));
static_assert(mentions(schemacpp::supported_value_diagnostic<FlattenFallbackHost>(),
                       "carries schemacpp::flatten together with "
                       "schemacpp::default_on_error"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<TransparentClassFallback>(),
             "carries schemacpp::transparent together with an object annotation"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<TransparentMemberFallback>(),
             "cannot carry schemacpp::default_on_error"));
static_assert(mentions(
    schemacpp::tools_diagnostic<^^invalid_default_on_error_tools::fallback_tool>(),
    "carries schemacpp::default_on_error, which applies to data members and "
    "classes"));
static_assert(
    mentions(schemacpp::tools_diagnostic<
                 ^^invalid_default_on_error_tools::fallback_defaulted_param>(),
             "carries schemacpp::default_on_error and has a default argument"));
static_assert(mentions(
    schemacpp::tools_diagnostic<
        ^^invalid_default_on_error_tools::fallback_required_param>(),
    "is required on input, so schemacpp::default_on_error does not apply to it; "
    "make it a std::optional with schemacpp::skip_null"));
