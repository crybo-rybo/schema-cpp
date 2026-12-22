#include "mentions.hpp"

#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <vector>

namespace normalization_tests {

using schemacpp::check;
using schemacpp::normalize;
using schemacpp::Status;

void trim(std::string& value) {
  value.erase(0, value.find_first_not_of(' '));
  value.erase(value.find_last_not_of(' ') + 1);
}

Status canonical(const std::string& value) {
  if (value == "Ada") {
    return {};
  }
  return std::unexpected(schemacpp::rejection("must be Ada"));
}

struct User {
  [[
    = check<&canonical>, = schemacpp::length{.min = 1, .max = 3}, = normalize<&trim>
  ]] std::string name;
};

struct Untouched {
  [[= schemacpp::length{.min = 1, .max = 3}]] std::string name;
};
static_assert(schemacpp::schema_v<User> == schemacpp::schema_v<Untouched>);

struct Maybe {
  [[= normalize<&trim>]] std::optional<std::string> nick = " default ";
  [[= normalize<&trim>]] std::optional<std::indirect<std::string>> note{};
};

TEST_CASE("member normalization precedes length and checks only on decode") {
  const auto user = schemacpp::decode<User>(R"({"name":"  Ada  "})");
  REQUIRE(user);
  CHECK(user->name == "Ada");
  const auto empty = schemacpp::decode<User>(R"({"name":"   "})");
  REQUIRE_FALSE(empty);
  REQUIRE(empty.error().issues.size() == 1);
  CHECK(empty.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
  CHECK(schemacpp::json_pointer(empty.error().issues[0].path) == "/name");
  const User raw{" Ada "};
  CHECK_FALSE(schemacpp::validate(raw));
  CHECK_FALSE(schemacpp::encode(raw, {.validate = true}));
  CHECK(schemacpp::encode(raw)->text == R"({"name":" Ada "})");
  CHECK(raw.name == " Ada ");
}

TEST_CASE("null, omission, indirect storage and patch replacements stay distinct") {
  auto model = schemacpp::decode<Maybe>(R"({"note":"  hello "})");
  REQUIRE(model);
  CHECK(model->nick == " default ");
  REQUIRE(model->note);
  CHECK(**model->note == "hello");
  const auto cleared = schemacpp::decode<Maybe>(R"({"nick":null,"note":null})");
  REQUIRE(cleared);
  CHECK_FALSE(cleared->nick);
  CHECK_FALSE(cleared->note);

  using Patch = schemacpp::patch_t<Maybe>;
  const auto patch = schemacpp::decode<Patch>(R"({"nick":" Ada "})");
  REQUIRE(patch);
  CHECK_FALSE(patch->note);
  REQUIRE(schemacpp::apply_patch(*model, *patch));
  CHECK(model->nick == "Ada");
  CHECK(**model->note == "hello");
  const auto clear = schemacpp::decode<Patch>(R"({"nick":null})");
  REQUIRE(clear);
  REQUIRE(clear->nick);
  CHECK_FALSE(*clear->nick);
  REQUIRE(schemacpp::apply_patch(*model, *clear));
  CHECK_FALSE(model->nick);
}

Status redact(std::string& text) {
  trim(text);
  if (text == "secret") {
    text.clear();
    return std::unexpected(schemacpp::rejection("is reserved", "private detail"));
  }
  return {};
}

struct Recover {
  [[
    = normalize<&redact>, = schemacpp::default_on_error,
    = schemacpp::alias{"legacy"}
  ]] std::string name = " original ";
};

TEST_CASE(
    "a rejecting normalizer rolls back the entire value and reports its input key") {
  std::vector<schemacpp::Error> recoveries;
  const auto result = schemacpp::decode<Recover>(
      R"({"legacy":" secret "})", {},
      [&](const schemacpp::Error& error) { recoveries.push_back(error); });
  REQUIRE(result);
  CHECK(result->name == " original ");
  REQUIRE(recoveries.size() == 1);
  const auto& error = recoveries.front();
  REQUIRE(error.issues.size() == 1);
  CHECK(error.issues[0].kind == schemacpp::IssueKind::failed_check);
  CHECK(schemacpp::json_pointer(error.issues[0].path) == "/legacy");
  CHECK(error.message.contains("private detail"));
  CHECK_FALSE(error.model_message.contains("private detail"));
  CHECK(error.model_message.contains("is reserved"));
}

struct Counts;
Status increment(Counts& counts) noexcept;

struct[[= normalize<&increment>]] Counts {
  [[ = schemacpp::alias{"old"}, = schemacpp::range{.min = 0, .max = 5} ]] int count;

  [[= schemacpp::validator]] Status valid() const {
    if (count == 2) {
      return {};
    }
    return std::unexpected(schemacpp::rejection("must finish at two"));
  }
};

Status increment(Counts& counts) noexcept {
  if (++counts.count == 4) {
    return std::unexpected(schemacpp::rejection("reserved count"));
  }
  return {};
}

struct Flat {
  [[= schemacpp::flatten]] Counts counts;
};

struct Nested {
  [[= schemacpp::default_on_error]] Counts counts{2};
};

TEST_CASE("class normalization precedes validators and rechecks changed fields") {
  const auto ok = schemacpp::decode<Flat>(R"({"count":1})");
  REQUIRE(ok);
  CHECK(ok->counts.count == 2);
  CHECK(schemacpp::validate(*ok));
  CHECK(ok->counts.count == 2);
  const auto initial = schemacpp::decode<Flat>(R"({"old":6})");
  REQUIRE_FALSE(initial);
  CHECK(schemacpp::json_pointer(initial.error().issues.at(0).path) == "/old");
  const auto changed = schemacpp::decode<Flat>(R"({"old":5})");
  REQUIRE_FALSE(changed);
  REQUIRE(changed.error().issues.size() == 1);
  CHECK(changed.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
  CHECK(schemacpp::json_pointer(changed.error().issues[0].path) == "/count");
  const auto rejected = schemacpp::decode<Counts>(R"({"count":3})");
  REQUIRE_FALSE(rejected);
  CHECK(rejected.error().model_message.contains("reserved count"));
  const auto recovered = schemacpp::decode<Nested>(R"({"counts":{"count":3}})");
  REQUIRE(recovered);
  CHECK(recovered->counts.count == 2);
}

void edit(User& value) { value.name = "Robert"; }

struct Edit {
  [[= normalize<&edit>]] User user;
};

TEST_CASE("member mutation cannot bypass checks in an already decoded child") {
  const auto result = schemacpp::decode<Edit>(R"({"user":{"name":"Ada"}})");
  REQUIRE_FALSE(result);
  REQUIRE(result.error().issues.size() == 1);
  CHECK(result.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
  CHECK(schemacpp::json_pointer(result.error().issues[0].path) == "/user/name");
}

struct Extras;
void edit_extra(Extras& values);
struct[[= normalize<&edit_extra>]] Extras {
  [[= schemacpp::extra]] std::map<std::string, User> entries;
};

void edit_extra(Extras& values) { edit(values.entries.at("first")); }

struct Envelope {
  [[= schemacpp::flatten]] Extras extra;
};

TEST_CASE("normalization rechecks typed extensions of a flattened class") {
  const auto value = schemacpp::decode<Envelope>(R"({"first":{"name":"Ada"}})");
  REQUIRE_FALSE(value);
  REQUIRE(value.error().issues.size() == 1);
  CHECK(schemacpp::json_pointer(value.error().issues.front().path) == "/first/name");
}

int initial_count{};
int compute() { return initial_count; }
Status positive(const int& value) {
  if (value > 0) {
    return {};
  }
  return std::unexpected(schemacpp::rejection("must be positive"));
}

struct Box;
void touch(Box&) {}
struct[[= normalize<&touch>]] Box {
  [[= check<&positive>]] int n = compute();
  int m;
};

struct Raised;
void lower(Raised& value);
struct[[= normalize<&lower>]] Raised {
  [[= check<&positive>]] int n{1};
};
void lower(Raised& value) { value.n = 0; }

struct Recovered;
void keep(Recovered&) {}
struct[[= normalize<&keep>]] Recovered {
  [[ = check<&positive>, = schemacpp::default_on_error ]] int n = compute();
};

struct Boxed {
  [[= schemacpp::flatten]] Box box;
};

[[= schemacpp::tool{"Store a box"}]] inline int store(Box box) { return box.m; }

TEST_CASE("a class normalizer keeps trusted defaults trusted") {
  constexpr schemacpp::DecodeOptions checked{.validate_defaults = true};
  const auto bad_default = [](const auto& result) {
    REQUIRE_FALSE(result);
    const auto& error = result.error();
    REQUIRE(error.issues.size() == 1);
    CHECK(error.issues[0].from_default);
    CHECK(error.issues[0].kind == schemacpp::IssueKind::failed_check);
    CHECK(schemacpp::json_pointer(error.issues[0].path) == "/n");
    CHECK(error.model_message.empty());
  };
  // An unchanged invalid initializer is trusted, as it is without a normalizer.
  CHECK(schemacpp::decode<Box>(R"({"m":1})"));
  CHECK(schemacpp::decode<Boxed>(R"({"m":1})"));
  CHECK(schemacpp::decode<Recovered>(R"({"n":"x"})"));
  bad_default(schemacpp::decode<Box>(R"({"m":1})", checked));
  bad_default(schemacpp::decode<Boxed>(R"({"m":1})", checked));
  bad_default(schemacpp::decode<Recovered>(R"({"n":"x"})", checked));

  // A value the normalizer leaves in an omitted member is the program's too.
  CHECK(schemacpp::decode<Raised>("{}"));
  bad_default(schemacpp::decode<Raised>("{}", checked));

  // A supplied member is still checked as input after the normalizer runs.
  const auto supplied = schemacpp::decode<Box>(R"({"m":1,"n":0})");
  REQUIRE_FALSE(supplied);
  CHECK_FALSE(supplied.error().issues.at(0).from_default);
  CHECK(supplied.error().model_message == "$.n must be positive");
  const auto lowered = schemacpp::decode<Raised>(R"({"n":5})");
  REQUIRE_FALSE(lowered);
  CHECK_FALSE(lowered.error().issues.at(0).from_default);

  const auto tools = schemacpp::bind<^^store>(checked);
  REQUIRE(tools.size() == 1);
  const auto rejected = tools[0].invoke(R"({"m":1})");
  bad_default(rejected);
  CHECK(rejected.error().stage == schemacpp::ErrorStage::invalid_default);
  const auto trusted = schemacpp::bind<^^store>();
  CHECK(trusted[0].invoke(R"({"m":1})"));
}

using Labels = std::map<std::string, int>;
void remove_old(Labels& values) { values.erase("old"); }
struct Details {
  [[ = normalize<&remove_old>,
     = schemacpp::properties{.min = 1, .max = 2} ]] Labels labels;
};

TEST_CASE("property limits bound map input work and check the normalized result") {
  CHECK_FALSE(schemacpp::decode<Details>(R"({"labels":{"old":0,"id":1,"age":2}})"));
  CHECK_FALSE(schemacpp::decode<Details>(R"({"labels":{"old":0}})"));
  const auto ok = schemacpp::decode<Details>(R"({"labels":{"old":0,"id":1}})");
  REQUIRE(ok);
  CHECK(ok->labels.size() == 1);
  CHECK(ok->labels.at("id") == 1);
}

struct Label;
void suffix(Label& label);

struct[[ = schemacpp::transparent, = normalize<&suffix> ]] Label {
  [[ = normalize<&trim>, = schemacpp::length{.max = 4} ]] std::string text;
};

void suffix(Label& label) { label.text += "!"; }

TEST_CASE("transparent member and wrapper transformations share the scalar path") {
  const auto result = schemacpp::decode<Label>(R"("  Ada  ")");
  REQUIRE(result);
  CHECK(result->text == "Ada!");
  const auto too_long = schemacpp::decode<Label>(R"("abcd")");
  REQUIRE_FALSE(too_long);
  CHECK(too_long.error().issues.front().path.empty());
}

void cap(float& f) noexcept {
  if (f > 1) {
    f = 1;
  }
}

struct Clamped {
  [[ = normalize<&cap>, = schemacpp::range{.max = 1} ]] float number;
};

TEST_CASE("changed floats use the normalized value while unmodified floats retain "
          "exact checks") {
  const auto clamped =
      schemacpp::decode<Clamped>(R"({"number":"2.5"})", {.coerce_scalars = true});
  REQUIRE(clamped);
  CHECK(clamped->number == 1.0F);
  CHECK_FALSE(schemacpp::decode<Clamped>(R"({"number":1.000000001})"));
}

[[= schemacpp::tool{"Return the normalized argument"}]] inline std::string
    echo([[= normalize<&trim>]] std::string text) {
  return text;
}

TEST_CASE("bound tool parameters normalize supplied values") {
  const auto tools = schemacpp::bind<^^echo>();
  const auto result = tools[0].invoke(schemacpp::Json{.text = R"({"text":"  Ada "})"});
  REQUIRE(result);
  CHECK(result->text == R"("Ada")");
}

void bad_copy(int);
struct WrongInt {
  [[= normalize<&bad_copy>]] int count;
};
struct Wrong {
  [[= normalize<&canonical>]] std::string name;
};
struct Null {
  [[= normalize<static_cast<void (*)(int&)>(nullptr)>]] int field;
};
struct NotFunction {
  [[= normalize<1>]] int field;
};
struct Multiple {
  [[ = normalize<&trim>, = normalize<&redact> ]] std::string name;
};
struct Misplaced {
  [[ = schemacpp::flatten, = normalize<&increment> ]] Counts counts;
};

static_assert(!schemacpp::SupportedValue<Wrong> && !schemacpp::SupportedValue<Null> &&
              !schemacpp::SupportedValue<NotFunction> &&
              !schemacpp::Decodable<Multiple> && !schemacpp::Decodable<Misplaced>);
static_assert(
    mentions(schemacpp::decodable_diagnostic<WrongInt>(),
             "a normalizer here takes int& and returns void or schemacpp::Status"));
static_assert(mentions(schemacpp::decodable_diagnostic<Wrong>(),
                       "a normalizer here takes"));
static_assert(mentions(schemacpp::decodable_diagnostic<Null>(),
                       "null function pointer"));
static_assert(mentions(schemacpp::decodable_diagnostic<NotFunction>(),
                       "pointer to a function"));
static_assert(mentions(schemacpp::supported_value_diagnostic<Multiple>(),
                       "has more than one schemacpp::normalize annotation"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<Misplaced>(),
             "place schemacpp::normalize on the flattened class or its fields"));

} // namespace normalization_tests
