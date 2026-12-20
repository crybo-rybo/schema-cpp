#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <limits>
#include <optional>
#include <scrydantic/codec.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace patch_workflows {

struct[[ = scrydantic::skip_null, = scrydantic::rename_all{scrydantic::camel_case} ]]
    Labels {
  std::optional<std::string> nick_name;
  std::variant<int, std::monostate> rank;
};

struct[[= scrydantic::ignore_unknown]] User {
  [[= scrydantic::name{"userName"}]] std::string name;
  [[= scrydantic::flatten]] Labels labels;
};

using Update = scrydantic::patch_t<User>;
using LabelUpdate = scrydantic::patch_t<Labels>;

template <typename Field>
concept Clearable = requires(Field& field) { scrydantic::clear_field(field); };

template <typename Type>
concept ChangeVisitable = requires(const Type& object) {
  scrydantic::for_each_change(object, [](std::string_view, const auto&) {});
};

static_assert(ChangeVisitable<Update>);
static_assert(!ChangeVisitable<User>);
static_assert(!ChangeVisitable<int>);
static_assert(std::same_as<decltype(LabelUpdate::nick_name),
                           std::optional<std::optional<std::string>>>);
static_assert(Clearable<decltype(LabelUpdate::nick_name)>);
static_assert(Clearable<decltype(LabelUpdate::rank)>);
static_assert(!Clearable<decltype(Update::name)>);
static_assert(!Clearable<std::optional<std::variant<int, std::string>>>);

static_assert(
    scrydantic::schema_v<Update> ==
    R"({"additionalProperties":false,"properties":{"nickName":{"anyOf":[)"
    R"({"type":"string"},{"type":"null"}]},"rank":{"anyOf":[{"type":"integer"},)"
    R"({"type":"null"}]},"userName":{"type":"string"}},"required":[],"type":"object"})");

using Entries = std::vector<std::string>;

Entries supplied(const Update& changes) {
  Entries entries{};
  scrydantic::for_each_change(changes, [&](std::string_view key, auto& value) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(value)>>);
    const auto json = scrydantic::encode(value);
    REQUIRE(json);
    entries.push_back(std::string(key) + "=" + json->text);
  });
  return entries;
}

void round_trip(User& user, const Update& changes, std::string_view expected,
                const Entries& entries) {
  CHECK(supplied(changes) == entries);
  const auto encoded = scrydantic::encode(changes);
  REQUIRE(encoded);
  CHECK(encoded->text == expected);
  const auto decoded = scrydantic::decode<Update>(*encoded);
  REQUIRE(decoded);
  CHECK(supplied(*decoded) == entries);
  REQUIRE(scrydantic::apply_patch(user, *decoded));
}

TEST_CASE("a patch visit unwraps only supplied fields, including explicit nulls") {
  User user{"Ada", {"A", 4}};
  Update change{};
  std::vector<std::string_view> keys{};
  scrydantic::for_each_field(change, [&](const auto& field, const auto& value) {
    CHECK_FALSE(value.has_value());
    keys.push_back(field.key);
  });
  CHECK(keys == std::vector<std::string_view>{"userName", "nickName", "rank"});
  round_trip(user, change, "{}", {});
  CHECK(user.labels.nick_name == "A");
  CHECK(std::get<int>(user.labels.rank) == 4);

  scrydantic::clear_field(change.labels.nick_name);
  scrydantic::clear_field(change.labels.rank);
  round_trip(user, change, R"({"nickName":null,"rank":null})",
             {"nickName=null", "rank=null"});
  CHECK_FALSE(user.labels.nick_name);
  CHECK(std::holds_alternative<std::monostate>(user.labels.rank));

  scrydantic::set_field(change.name, "Alan");
  scrydantic::set_field(change.labels.nick_name, "Al");
  scrydantic::set_field(change.labels.rank, 7);
  round_trip(user, change, R"({"nickName":"Al","rank":7,"userName":"Alan"})",
             {R"(userName="Alan")", R"(nickName="Al")", "rank=7"});
  CHECK(user.name == "Alan");
  CHECK(user.labels.nick_name == "Al");
  CHECK(std::get<int>(user.labels.rank) == 7);

  scrydantic::omit_field(change.name);
  change.labels.nick_name = std::nullopt;
  change.labels.rank.emplace(std::monostate{});
  round_trip(user, change, R"({"rank":null})", {"rank=null"});
  CHECK(user.labels.nick_name == "Al");
  CHECK_FALSE(scrydantic::decode<Update>(R"({"userName":null})"));
  CHECK_FALSE(scrydantic::decode<Update>(R"({"typo":1})"));
}

struct Payload {
  std::string text;
  std::vector<int> numbers;
  std::optional<int> revision;
};

struct Unchecked {
  [[= scrydantic::flatten]] Payload data;
  int count{1};
};

struct Checked {
  [[= scrydantic::flatten]] Payload data;
  [[= scrydantic::range{.min = 1}]] int count{1};
};

template <typename Model> void check_transfer() {
  scrydantic::patch_t<Model> change{};
  auto& data = change.data;
  data.text.emplace(4096, 'x');
  data.numbers.emplace(4096, 5);
  scrydantic::clear_field(data.revision);
  const void* text = data.text->data();
  const auto* numbers = data.numbers->data();
  for (int pass = 0; pass < 2; ++pass) {
    Model copy{};
    copy.data.revision = 2;
    REQUIRE(scrydantic::apply_patch(copy, change));
    CHECK(copy.data.text == *data.text);
    CHECK(copy.data.text.data() != text);
    CHECK(copy.data.numbers == *data.numbers);
    CHECK(copy.data.numbers.data() != numbers);
    CHECK_FALSE(copy.data.revision);
  }

  Model model{};
  model.data.revision = 2;
  REQUIRE(scrydantic::apply_patch(model, std::move(change)));
  CHECK(model.data.text.data() == text);
  CHECK(model.data.numbers.data() == numbers);
  CHECK_FALSE(model.data.revision);
  CHECK(model.count == 1);
}

TEST_CASE("applying a patch copies lvalues and consumes rvalue replacements") {
  check_transfer<Unchecked>();
  check_transfer<Checked>();
  static_assert([] {
    Unchecked target{};
    scrydantic::patch_t<Unchecked> changes{};
    scrydantic::set_field(changes.data.text, "new");
    return scrydantic::apply_patch(target, std::move(changes)) &&
           target.data.text == "new" && target.count == 1;
  }());

  // The migration guide names the reusable overload with an explicit pointer.
  using Apply =
      scrydantic::Status (*)(Unchecked&, const scrydantic::patch_t<Unchecked>&);
  constexpr Apply apply = &scrydantic::apply_patch<Unchecked>;
  Unchecked target{};
  scrydantic::patch_t<Unchecked> changes{};
  scrydantic::set_field(changes.data.text, "kept");
  REQUIRE(apply(target, changes));
  CHECK(target.data.text == "kept");
}

TEST_CASE("a consumed patch cannot commit an invalid candidate") {
  Checked target{};
  target.data.text = "original";
  target.data.revision = 9;
  scrydantic::patch_t<Checked> changes{};
  changes.data.text.emplace(4096, 'x');
  scrydantic::clear_field(changes.data.revision);
  changes.count = 0;
  const auto status = scrydantic::apply_patch(target, std::move(changes));
  REQUIRE_FALSE(status);
  CHECK(target.data.text == "original");
  CHECK(target.data.revision == 9);
  CHECK(target.count == 1);
}

struct Point {
  int x;
  int y;
  bool operator==(const Point&) const = default;
};

struct Record {
  [[= scrydantic::flatten]] User user;
  std::array<int, 2> bounds;
  Point position;
  bool visible;
};

std::string encoded_text(const auto& value) {
  const auto json = scrydantic::encode(value);
  REQUIRE(json);
  return json->text;
}

TEST_CASE("diff compares each JSON field and replaces a nested object as a unit") {
  const Record before{
      .user = {"Ada", {"A", 4}}, .bounds = {1, 3}, .position = {4, 7}, .visible = true};
  CHECK(encoded_text(scrydantic::diff(before, before)) == "{}");

  Record after = before;
  after.user.name = "Eve";
  after.user.labels.nick_name.reset();
  after.user.labels.rank = std::monostate{};
  after.bounds[1] = 5;
  after.position.y = 8;

  const auto change = scrydantic::diff(before, after);
  CHECK_FALSE(change.visible);
  const auto json = encoded_text(change);
  CHECK(json == R"({"bounds":[1,5],"nickName":null,"position":{"x":4,"y":8},)"
                R"("rank":null,"userName":"Eve"})");
  auto decoded = scrydantic::decode<scrydantic::patch_t<Record>>(json);
  REQUIRE(decoded);
  Record copy = before;
  REQUIRE(scrydantic::apply_patch(copy, std::move(*decoded)));
  CHECK(encoded_text(copy) == encoded_text(after));
  REQUIRE(scrydantic::apply_patch(copy, scrydantic::diff(after, before)));
  CHECK(encoded_text(copy) == encoded_text(before));
}

TEST_CASE("a generated patch goes through normal application checks") {
  Checked target{};
  Checked invalid{};
  invalid.count = 0;
  invalid.data.text = "rejected";
  CHECK_FALSE(scrydantic::apply_patch(target, scrydantic::diff(target, invalid)));
  CHECK(target.data.text.empty());
  CHECK(target.count == 1);
}

TEST_CASE("diff compares raw JSON by text and floating values by C++ equality") {
  struct Reading {
    double value;
    scrydantic::Json raw;
  };
  const Reading before{0.0, {"[1]"}};
  const Reading after{-0.0, {"[ 1 ]"}};
  const auto change = scrydantic::diff(before, after);
  CHECK_FALSE(change.value);
  REQUIRE(change.raw);
  CHECK(change.raw->text == "[ 1 ]");

  const Reading nan{std::numeric_limits<double>::quiet_NaN(), {"null"}};
  const auto nonreflexive = scrydantic::diff(nan, nan);
  CHECK(nonreflexive.value.has_value());
  CHECK_FALSE(nonreflexive.raw);
  CHECK_FALSE(scrydantic::encode(nonreflexive));
}

} // namespace patch_workflows
