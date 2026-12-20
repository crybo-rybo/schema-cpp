// DecodeOptions::require_all_members: recursive explicit presence across
// aggregates, containers, optionals, indirect, transparent, adapters, flatten,
// variants, aliases, non-wire members, default_on_error, validate_defaults,
// callbacks, structured paths, and bound tools without changing schemas.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace {

namespace sc = schemacpp;
constexpr sc::DecodeOptions strict{.require_all_members = true};

struct Leaf {
  int v = 7;
  std::string s = "init";
  bool operator==(const Leaf&) const = default;
};

struct[[= sc::transparent]] BoxLeaf {
  Leaf inner{};
};

struct WirePt {
  int x = 1;
  int y = 2;
};

class AdaptedPt {
public:
  AdaptedPt() = default;
  explicit AdaptedPt(const int sum) : sum_{sum} {}
  [[nodiscard]] int sum() const noexcept { return sum_; }
  bool operator==(const AdaptedPt&) const = default;

private:
  int sum_{};
};

int from_wire_calls = 0;

} // namespace

template <> struct schemacpp::adapter<AdaptedPt> {
  using wire_type = WirePt;
  static Result<AdaptedPt> from_wire(const wire_type w) {
    ++from_wire_calls;
    return AdaptedPt{w.x + w.y};
  }
  static Result<wire_type> to_wire(const AdaptedPt& p) {
    return wire_type{.x = p.sum(), .y = 0};
  }
};

namespace {

struct[[= sc::tag{"circle"}]] Circle {
  double r = 1.0;
};
struct[[= sc::tag{"square"}]] Square {
  double side = 2.0;
  bool operator==(const Square&) const = default;
};
struct[[ = sc::tag{"plain"}, = sc::default_tag ]] PlainNote {
  std::string text = "hi";
  bool operator==(const PlainNote&) const = default;
};
struct[[= sc::tag{"code"}]] CodeNote {
  std::string lang = "cpp";
};
using Shape = std::variant<Circle, Square>;
using Note = std::variant<PlainNote, CodeNote>;
using Choice = std::variant<int, Leaf>;
struct Node {
  int id = 0;
  std::optional<std::indirect<Node>> next{};
};
struct Empty {};

struct Nested {
  int n = 5;
  Leaf direct{};
  std::optional<Leaf> opt{};
  std::indirect<Leaf> boxed{};
  BoxLeaf wrapped{};
  AdaptedPt pt{};
  std::vector<Leaf> list{};
  std::array<Leaf, 2> arr{};
  std::map<std::string, Leaf> map{};
  std::tuple<int, Leaf> tup{};
  Shape shape = Circle{};
  Choice choice = 0;
};

struct[[= sc::rename_all{sc::naming_rule::camel_case}]] WireNames {
  [[= sc::alias{"old_max"}]] int max_retries = 3;
  [[ = sc::name{"wire_lbl"}, = sc::alias{"lbl"} ]] std::string label = "ok";
  std::string base_url = "https://example.test";
};

struct FlatPart {
  [[= sc::skip]] int inner_skip = 9;
  int page = 1;
  std::string cur = "start";
};

struct FlatAndNonWire {
  [[= sc::skip]] int hidden = 42;
  std::string q = "all";
  [[= sc::flatten]] FlatPart paging = {.inner_skip = 9, .page = 2, .cur = "init"};
  [[= sc::extra]] std::map<std::string, Leaf> ext{};
};

struct OptModes {
  std::optional<int> plain{};
  std::optional<int> init = 7;
  [[= sc::skip_null]] std::optional<int> skipped = 9;
  [[= sc::skip_null]] std::optional<Leaf> obj;
  bool operator==(const OptModes&) const = default;
};

struct[[= sc::skip_null]] ClassSkipNull {
  std::optional<int> a;
  std::optional<Leaf> b;
  bool operator==(const ClassSkipNull&) const = default;
};

struct Recoverable {
  [[ = sc::default_on_error, = sc::range{.min = 1, .max = 10} ]] int good = 5;
  [[ = sc::default_on_error, = sc::range{.min = 1, .max = 10} ]] int bad = 0;
  [[ = sc::skip_null, = sc::default_on_error ]] std::optional<int> opt;
  [[
    = sc::default_on_error, = sc::alias{"old_lim"}, = sc::range{.min = 1, .max = 100}
  ]] int lim = 20;
  bool operator==(const Recoverable&) const = default;
};

struct[[= sc::default_on_error]] ClassRecover {
  int n = 3;
  [[= sc::skip_null]] std::optional<std::string> tag;
  Leaf child = {.v = 11, .s = "fb"};
};

struct Counts {
  int na{}, nb{}, ca{}, cb{}, cls{}, rec{};
  bool operator==(const Counts&) const = default;
} g_counts{};

void trim_lead(std::string& s, int& c) {
  ++c;
  if (!s.empty() && s.front() == ' ') {
    s.erase(0, 1);
  }
}
void trim_a(std::string& s) { trim_lead(s, g_counts.na); }
void trim_b(std::string& s) { trim_lead(s, g_counts.nb); }
sc::Status non_empty(const std::string& s, int& c) {
  ++c;
  return s.empty() ? sc::fail("empty") : sc::Status{};
}
sc::Status check_a(const std::string& s) { return non_empty(s, g_counts.ca); }
sc::Status check_b(const std::string& s) { return non_empty(s, g_counts.cb); }

struct Instrumented {
  [[ = sc::normalize<&trim_a>, = sc::check<&check_a> ]] std::string a = "a";
  [[ = sc::default_on_error, = sc::normalize<&trim_b>,
     = sc::check<&check_b> ]] std::string b = "b";
  [[= sc::validator]] sc::Status whole() const {
    ++g_counts.cls;
    return a == b ? sc::fail("same") : sc::Status{};
  }
};

using Lines = std::vector<std::string>;

[[nodiscard]] Lines issue_lines(const sc::Error& err) {
  Lines out{};
  for (const auto& i : err.issues) {
    out.push_back(std::string{sc::enumerator_name(i.kind)} + " " +
                  sc::json_path(i.path) + " " + i.reason);
  }
  return out;
}

[[nodiscard]] Lines missing_at(const std::initializer_list<std::string_view> paths) {
  Lines out{};
  for (const auto p : paths) {
    out.push_back("missing_member " + std::string{p} + " is a required member");
  }
  return out;
}

template <typename T>
void expect_fail_all(const std::string_view text, const sc::DecodeOptions& opts,
                     const Lines& expected) {
  const auto view = sc::JsonView::parse(text);
  REQUIRE(view);
  for (const auto& r :
       {sc::decode<T>(text, opts), sc::decode<T>(sc::Json{std::string{text}}, opts),
        sc::decode<T>(*view, opts)}) {
    REQUIRE_FALSE(r);
    CHECK(issue_lines(r.error()) == expected);
  }
}

template <typename T>
[[nodiscard]] T decode_all(const std::string_view text, const sc::DecodeOptions& opts) {
  const auto view = sc::JsonView::parse(text);
  REQUIRE(view);
  const auto a = sc::decode<T>(text, opts);
  const auto b = sc::decode<T>(sc::Json{std::string{text}}, opts);
  const auto c = sc::decode<T>(*view, opts);
  REQUIRE(a.has_value());
  REQUIRE(b.has_value());
  REQUIRE(c.has_value());
  const auto enc = sc::encode(*a)->text;
  CHECK(sc::encode(*b)->text == enc);
  CHECK(sc::encode(*c)->text == enc);
  return *a;
}

} // namespace

namespace strict_tools {
namespace sc = schemacpp;

[[= sc::tool{"Join"}]] inline std::string join(std::string a, std::string b = "b",
                                               std::string c = "c") {
  return a + b + c;
}

[[= sc::tool{"Search"}]] inline std::string
    search(std::string q,
           [[ = sc::skip_null, = sc::default_on_error,
              = sc::range{.min = 1} ]] std::optional<int>
               lim) {
  return q + ":" + (lim ? std::to_string(*lim) : "def");
}

} // namespace strict_tools

namespace {

class Box {
public:
  [[= sc::tool{"Step"}]] int step(int d = 1) const { return base_ + d; }
  [[= sc::tool{"Read"}]] int read(Leaf l) const { return base_ + l.v; }

private:
  int base_{10};
};

TEST_CASE("require_all_members enforces recursive presence and structured paths") {
  CHECK(decode_all<Leaf>("{}", {}) == Leaf{.v = 7, .s = "init"});
  static_cast<void>(decode_all<Empty>("{}", strict));
  expect_fail_all<Leaf>("{}", strict, missing_at({"$.v", "$.s"}));
  CHECK(decode_all<Leaf>(R"({"v":7,"s":"init"})", strict) == Leaf{.v = 7, .s = "init"});

  from_wire_calls = 0;
  constexpr std::string_view bad = R"({
    "n":1,"direct":{"v":2},"opt":{"s":"o"},"boxed":{"v":3},"wrapped":{"s":"w"},
    "pt":{"x":4},"list":[{"v":1,"s":"ok"},{"v":2}],"arr":[{"s":"a"},{"v":5,"s":"b"}],
    "map":{"k.1":{"v":6}},"tup":[9,{"s":"t"}],"shape":{"type":"circle"},"choice":{"v":8}
  })";
  const Lines want = missing_at(
      {"$.direct.s", "$.opt.v", "$.boxed.s", "$.wrapped.v", "$.pt.y", "$.list[1].s",
       "$.arr[0].v", "$.map[\"k.1\"].s", "$.tup[1].v", "$.shape.r", "$.choice.s"});
  expect_fail_all<Nested>(bad, strict, want);
  CHECK(from_wire_calls == 0);

  const auto err = sc::decode<Nested>(bad, strict).error();
  REQUIRE(err.issues.size() == want.size());
  for (const auto& i : err.issues) {
    CHECK(i.kind == sc::IssueKind::missing_member);
    CHECK_FALSE(i.from_default);
  }
  CHECK(err.issues[5].path == std::vector<sc::PathSegment>{std::string{"list"},
                                                           std::size_t{1},
                                                           std::string{"s"}});
  CHECK(sc::json_pointer(err.issues[5].path) == "/list/1/s");
  CHECK(sc::json_pointer(err.issues[7].path) == "/map/k.1/s");
  CHECK(sc::json_pointer(err.issues[9].path) == "/shape/r");

  constexpr std::string_view ok_json = R"({
    "n":1,"direct":{"v":2,"s":"d"},"opt":null,"boxed":{"v":3,"s":"b"},
    "wrapped":{"v":4,"s":"w"},"pt":{"x":4,"y":6},
    "list":[{"v":1,"s":"l0"},{"v":2,"s":"l1"}],"arr":[{"v":5,"s":"a0"},{"v":6,"s":"a1"}],
    "map":{"k.1":{"v":7,"s":"m"}},"tup":[9,{"v":8,"s":"p"}],
    "shape":{"type":"square","side":3.5},"choice":{"v":10,"s":"c"}
  })";
  const auto got = decode_all<Nested>(ok_json, strict);
  CHECK(from_wire_calls == 3);
  CHECK_FALSE(got.opt.has_value());
  CHECK(got.pt == AdaptedPt{10});
  CHECK(std::get<Square>(got.shape) == Square{.side = 3.5});
  CHECK(got.choice == Choice{Leaf{.v = 10, .s = "c"}});
}

TEST_CASE("require_all_members covers default_tag, recursive indirect, and coercion") {
  expect_fail_all<Note>("{}", strict, missing_at({"$.text"}));
  CHECK(std::get<PlainNote>(decode_all<Note>(R"({"text":"ok"})", strict)) ==
        PlainNote{.text = "ok"});

  expect_fail_all<Node>(R"({"id":1,"next":{"id":2}})", strict,
                        missing_at({"$.next.next"}));
  const auto n = decode_all<Node>(R"({"id":1,"next":{"id":2,"next":null}})", strict);
  REQUIRE(n.next);
  CHECK((*n.next)->id == 2);
  CHECK_FALSE((*n.next)->next);

  expect_fail_all<Leaf>(R"("{}")",
                        {.coerce_structures = true, .require_all_members = true},
                        missing_at({"$.v", "$.s"}));
}

TEST_CASE("require_all_members handles aliases, rename_all, skip, extra, flatten, and "
          "optionals") {
  const auto aliased =
      decode_all<WireNames>(R"({"old_max":3,"lbl":"a","baseUrl":"https://x"})", strict);
  CHECK(aliased.max_retries == 3);
  CHECK(aliased.label == "a");
  expect_fail_all<WireNames>("{}", strict,
                             missing_at({"$.maxRetries", "$.wire_lbl", "$.baseUrl"}));
  expect_fail_all<WireNames>(
      R"({"maxRetries":1,"old_max":2,"wire_lbl":"ok","baseUrl":"u"})", strict,
      Lines{"conflicting_member $.old_max cannot be supplied with \"maxRetries\" "
            "because both name the same field"});

  expect_fail_all<FlatAndNonWire>("{}", strict, missing_at({"$.q", "$.page", "$.cur"}));
  const auto flat =
      decode_all<FlatAndNonWire>(R"({"q":"x","page":3,"cur":"c"})", strict);
  CHECK(flat.hidden == 42);
  CHECK(flat.paging.inner_skip == 9);
  CHECK(flat.ext.empty());
  expect_fail_all<FlatAndNonWire>(R"({"q":"x","page":3,"cur":"c","e":{"v":5}})", strict,
                                  missing_at({"$.e.s"}));
  CHECK(decode_all<FlatAndNonWire>(
            R"({"q":"x","page":3,"cur":"c","e":{"v":5,"s":"ok"}})", strict)
            .ext.at("e") == Leaf{.v = 5, .s = "ok"});

  expect_fail_all<OptModes>("{}", strict,
                            missing_at({"$.plain", "$.init", "$.skipped", "$.obj"}));
  CHECK(decode_all<OptModes>(R"({"plain":null,"init":null,"skipped":null,"obj":null})",
                             strict) ==
        OptModes{std::nullopt, std::nullopt, std::nullopt, std::nullopt});
  expect_fail_all<OptModes>(R"({"plain":1,"init":2,"skipped":3,"obj":{"v":5}})", strict,
                            missing_at({"$.obj.s"}));
  expect_fail_all<ClassSkipNull>("{}", strict, missing_at({"$.a", "$.b"}));
  CHECK(decode_all<ClassSkipNull>(R"({"a":null,"b":null})", strict) == ClassSkipNull{});
}

TEST_CASE("require_all_members distinguishes absent keys from bad values under "
          "default_on_error and validate_defaults") {
  constexpr sc::DecodeOptions strict_val{.validate_defaults = true,
                                         .require_all_members = true};
  int recs = 0;
  const auto miss =
      sc::decode<Recoverable>("{}", strict_val, [&](const sc::Error&) { ++recs; });
  REQUIRE_FALSE(miss);
  CHECK(recs == 0);
  CHECK(issue_lines(miss.error()) == missing_at({"$.good", "$.bad", "$.opt", "$.lim"}));
  CHECK_FALSE(miss.error().model_message.empty());
  for (const auto& i : miss.error().issues) {
    CHECK_FALSE(i.from_default);
  }

  Lines log{};
  const auto ok = sc::decode<Recoverable>(
      R"({"good":99,"bad":99,"opt":"x","old_lim":999})", strict,
      [&](const sc::Error& e) { log.push_back(e.model_message); });
  REQUIRE(ok);
  CHECK(*ok == Recoverable{});
  CHECK(log == Lines{"$.good must be at most 10", "$.bad must be at most 10",
                     "$.opt must be an integer", "$.old_lim must be at most 100"});

  log.clear();
  const auto bad_def = sc::decode<Recoverable>(
      R"({"good":99,"bad":99,"opt":"x","lim":999})", strict_val,
      [&](const sc::Error& e) { log.push_back(e.model_message); });
  REQUIRE_FALSE(bad_def);
  CHECK(log.size() == 4U);
  REQUIRE(bad_def.error().issues.size() == 1U);
  CHECK(bad_def.error().issues[0].from_default);
  CHECK(bad_def.error().message == "default $.bad must be at least 1");
  CHECK(bad_def.error().model_message.empty());

  recs = 0;
  const auto cls_miss =
      sc::decode<ClassRecover>("{}", strict, [&](const sc::Error&) { ++recs; });
  REQUIRE_FALSE(cls_miss);
  CHECK(recs == 0);
  CHECK(issue_lines(cls_miss.error()) == missing_at({"$.n", "$.tag", "$.child"}));

  constexpr std::string_view partial = R"({"n":1,"tag":null,"child":{"v":1}})";
  for (const auto options : {strict, strict_val}) {
    expect_fail_all<ClassRecover>(partial, options, missing_at({"$.child.s"}));
    const auto inner_miss =
        sc::decode<ClassRecover>(partial, options, [&](const sc::Error&) { ++recs; });
    REQUIRE_FALSE(inner_miss);
    CHECK(recs == 0);
  }

  expect_fail_all<ClassRecover>(R"({"n":1,"tag":null,"child":{}})", strict,
                                missing_at({"$.child.v", "$.child.s"}));

  log.clear();
  const auto invalid = sc::decode<ClassRecover>(
      R"({"n":1,"tag":null,"child":{"v":1,"s":42}})", strict,
      [&](const sc::Error& e) { log.push_back(e.model_message); });
  REQUIRE(invalid);
  CHECK(invalid->child == Leaf{.v = 11, .s = "fb"});
  CHECK(log == Lines{"$.child.s must be a string"});

  const auto relaxed = sc::decode<Recoverable>("{}", {.validate_defaults = true});
  REQUIRE_FALSE(relaxed);
  CHECK(relaxed.error().message == "default $.bad must be at least 1");
}

TEST_CASE("require_all_members runs callbacks once without a second pass") {
  g_counts = {};
  REQUIRE(sc::decode<Instrumented>(R"({"a":" x","b":" y"})", strict,
                                   [&](const sc::Error&) { ++g_counts.rec; }));
  CHECK(g_counts == Counts{.na = 1, .nb = 1, .ca = 1, .cb = 1, .cls = 1});

  g_counts = {};
  const auto omitted = sc::decode<Instrumented>(
      R"({"a":" x"})", strict, [&](const sc::Error&) { ++g_counts.rec; });
  REQUIRE_FALSE(omitted);
  CHECK(issue_lines(omitted.error()) == missing_at({"$.b"}));
  CHECK(g_counts == Counts{.na = 1, .ca = 1});

  g_counts = {};
  const auto rec = sc::decode<Instrumented>(
      R"({"a":" x","b":" "})", {.validate_defaults = true, .require_all_members = true},
      [&](const sc::Error&) { ++g_counts.rec; });
  REQUIRE(rec);
  CHECK(rec->b == "b");
  CHECK(g_counts == Counts{.na = 1, .nb = 1, .ca = 1, .cb = 2, .cls = 1, .rec = 1});
}

TEST_CASE(
    "require_all_members works with bound tools without duplicate missing issues") {
  const auto sj = sc::bind<^^strict_tools::join>(strict);
  const auto rj = sc::bind<^^strict_tools::join>();
  CHECK(sj[0].input_schema.text == rj[0].input_schema.text);

  const auto skip_txt = sj[0].invoke(R"({"a":"1","c":"3"})");
  REQUIRE_FALSE(skip_txt);
  CHECK(skip_txt.error().stage == sc::ErrorStage::arguments);
  CHECK(issue_lines(skip_txt.error()) == missing_at({"$.b"}));
  CHECK(
      issue_lines(sj[0].invoke(*sc::JsonView::parse(R"({"a":"1","c":"3"})")).error()) ==
      missing_at({"$.b"}));
  CHECK(issue_lines(rj[0].invoke(R"({"a":"1","c":"3"})").error()) ==
        Lines{"missing_member $.b is required when \"c\" is given"});
  CHECK(issue_lines(sj[0].invoke(R"({"a":"1"})").error()) ==
        missing_at({"$.b", "$.c"}));
  CHECK(sj[0].invoke(R"({"a":"1","b":"2","c":"3"})")->text == R"("123")");
  CHECK(sj[0].invoke(*sc::JsonView::parse(R"({"a":"1","b":"2","c":"3"})"))->text ==
        R"("123")");

  const auto srch = sc::bind<^^strict_tools::search>(strict);
  CHECK(issue_lines(srch[0].invoke(R"({"q":"cats"})").error()) ==
        missing_at({"$.lim"}));
  CHECK(srch[0].invoke(R"({"q":"cats","lim":null})")->text == R"("cats:def")");
  CHECK(srch[0].invoke(R"({"q":"cats","lim":0})")->text == R"("cats:def")");
  CHECK(srch[0].invoke(R"({"q":"cats","lim":5})")->text == R"("cats:5")");

  const auto box = sc::bind(std::make_shared<Box>(), strict);
  REQUIRE_FALSE(box[0].invoke("{}"));
  CHECK(box[0].invoke(R"({"d":5})")->text == "15");
  REQUIRE_FALSE(box[1].invoke("{}"));
  CHECK(box[1].invoke(R"({"v":4,"s":"x"})")->text == "14");

  const auto manual =
      sc::make_tool<Leaf>("leaf", "Leaf", [](const Leaf& l) { return l.v; }, strict);
  REQUIRE_FALSE(manual.invoke("{}"));
  CHECK(manual.invoke(R"({"v":9,"s":"ok"})")->text == "9");
}

} // namespace
