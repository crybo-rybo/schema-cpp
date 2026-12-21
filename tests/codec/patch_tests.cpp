#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <limits>
#include <memory_resource>
#include <optional>
#include <schemacpp/codec.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace patch_workflows {

struct[[ = schemacpp::skip_null, = schemacpp::rename_all{schemacpp::camel_case} ]]
    Labels {
  std::optional<std::string> nick_name;
  std::variant<int, std::monostate> rank;
};

struct[[= schemacpp::ignore_unknown]] User {
  [[= schemacpp::name{"userName"}]] std::string name;
  [[= schemacpp::flatten]] Labels labels;
};

using Update = schemacpp::patch_t<User>;
using LabelUpdate = schemacpp::patch_t<Labels>;

template <typename Field>
concept Clearable = requires(Field& field) { schemacpp::clear_field(field); };

template <typename Type>
concept ChangeVisitable = requires(const Type& object) {
  schemacpp::for_each_change(object, [](std::string_view, const auto&) {});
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
    schemacpp::schema_v<Update> ==
    R"({"additionalProperties":false,"properties":{"nickName":{"anyOf":[)"
    R"({"type":"string"},{"type":"null"}]},"rank":{"anyOf":[{"type":"integer"},)"
    R"({"type":"null"}]},"userName":{"type":"string"}},"required":[],"type":"object"})");

using Entries = std::vector<std::string>;

Entries supplied(const Update& changes) {
  Entries entries{};
  schemacpp::for_each_change(changes, [&](std::string_view key, auto& value) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(value)>>);
    const auto json = schemacpp::encode(value);
    REQUIRE(json);
    entries.push_back(std::string(key) + "=" + json->text);
  });
  return entries;
}

void round_trip(User& user, const Update& changes, std::string_view expected,
                const Entries& entries) {
  CHECK(supplied(changes) == entries);
  const auto encoded = schemacpp::encode(changes);
  REQUIRE(encoded);
  CHECK(encoded->text == expected);
  const auto decoded = schemacpp::decode<Update>(*encoded);
  REQUIRE(decoded);
  CHECK(supplied(*decoded) == entries);
  REQUIRE(schemacpp::apply_patch(user, *decoded));
}

TEST_CASE("a patch visit unwraps only supplied fields, including explicit nulls") {
  User user{"Ada", {"A", 4}};
  Update change{};
  std::vector<std::string_view> keys{};
  schemacpp::for_each_field(change, [&](const auto& field, const auto& value) {
    CHECK_FALSE(value.has_value());
    keys.push_back(field.key);
  });
  CHECK(keys == std::vector<std::string_view>{"userName", "nickName", "rank"});
  round_trip(user, change, "{}", {});
  CHECK(user.labels.nick_name == "A");
  CHECK(std::get<int>(user.labels.rank) == 4);

  schemacpp::clear_field(change.labels.nick_name);
  schemacpp::clear_field(change.labels.rank);
  round_trip(user, change, R"({"nickName":null,"rank":null})",
             {"nickName=null", "rank=null"});
  CHECK_FALSE(user.labels.nick_name);
  CHECK(std::holds_alternative<std::monostate>(user.labels.rank));

  schemacpp::set_field(change.name, "Alan");
  schemacpp::set_field(change.labels.nick_name, "Al");
  schemacpp::set_field(change.labels.rank, 7);
  round_trip(user, change, R"({"nickName":"Al","rank":7,"userName":"Alan"})",
             {R"(userName="Alan")", R"(nickName="Al")", "rank=7"});
  CHECK(user.name == "Alan");
  CHECK(user.labels.nick_name == "Al");
  CHECK(std::get<int>(user.labels.rank) == 7);

  schemacpp::omit_field(change.name);
  change.labels.nick_name = std::nullopt;
  change.labels.rank.emplace(std::monostate{});
  round_trip(user, change, R"({"rank":null})", {"rank=null"});
  CHECK(user.labels.nick_name == "Al");
  CHECK_FALSE(schemacpp::decode<Update>(R"({"userName":null})"));
  CHECK_FALSE(schemacpp::decode<Update>(R"({"typo":1})"));
}

struct Payload {
  std::string text;
  std::vector<int> numbers;
  std::optional<int> revision;
};

struct Unchecked {
  [[= schemacpp::flatten]] Payload data;
  int count{1};
};

struct Checked {
  [[= schemacpp::flatten]] Payload data;
  [[= schemacpp::range{.min = 1}]] int count{1};
};

template <typename Model> void check_transfer() {
  schemacpp::patch_t<Model> change{};
  auto& data = change.data;
  data.text.emplace(4096, 'x');
  data.numbers.emplace(4096, 5);
  schemacpp::clear_field(data.revision);
  const void* text = data.text->data();
  const auto* numbers = data.numbers->data();
  for (int pass = 0; pass < 2; ++pass) {
    Model copy{};
    copy.data.revision = 2;
    REQUIRE(schemacpp::apply_patch(copy, change));
    CHECK(copy.data.text == *data.text);
    CHECK(copy.data.text.data() != text);
    CHECK(copy.data.numbers == *data.numbers);
    CHECK(copy.data.numbers.data() != numbers);
    CHECK_FALSE(copy.data.revision);
  }

  Model model{};
  model.data.revision = 2;
  REQUIRE(schemacpp::apply_patch(model, std::move(change)));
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
    schemacpp::patch_t<Unchecked> changes{};
    schemacpp::set_field(changes.data.text, "new");
    return schemacpp::apply_patch(target, std::move(changes)) &&
           target.data.text == "new" && target.count == 1;
  }());

  // The guide names the reusable overload with an explicit pointer type.
  using Apply = schemacpp::Status (*)(Unchecked&, const schemacpp::patch_t<Unchecked>&);
  constexpr Apply apply = &schemacpp::apply_patch<Unchecked>;
  Unchecked target{};
  schemacpp::patch_t<Unchecked> changes{};
  schemacpp::set_field(changes.data.text, "kept");
  REQUIRE(apply(target, changes));
  CHECK(target.data.text == "kept");
}

TEST_CASE("a consumed patch cannot commit an invalid candidate") {
  Checked target{};
  target.data.text = "original";
  target.data.revision = 9;
  schemacpp::patch_t<Checked> changes{};
  changes.data.text.emplace(4096, 'x');
  schemacpp::clear_field(changes.data.revision);
  changes.count = 0;
  const auto status = schemacpp::apply_patch(target, std::move(changes));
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
  [[= schemacpp::flatten]] User user;
  std::array<int, 2> bounds;
  Point position;
  bool visible;
};

std::string encoded_text(const auto& value) {
  const auto json = schemacpp::encode(value);
  REQUIRE(json);
  return json->text;
}

TEST_CASE("diff compares each JSON field and replaces a nested object as a unit") {
  const Record before{
      .user = {"Ada", {"A", 4}}, .bounds = {1, 3}, .position = {4, 7}, .visible = true};
  CHECK(encoded_text(schemacpp::diff(before, before)) == "{}");

  Record after = before;
  after.user.name = "Eve";
  after.user.labels.nick_name.reset();
  after.user.labels.rank = std::monostate{};
  after.bounds[1] = 5;
  after.position.y = 8;

  const auto change = schemacpp::diff(before, after);
  CHECK_FALSE(change.visible);
  const auto json = encoded_text(change);
  CHECK(json == R"({"bounds":[1,5],"nickName":null,"position":{"x":4,"y":8},)"
                R"("rank":null,"userName":"Eve"})");
  auto decoded = schemacpp::decode<schemacpp::patch_t<Record>>(json);
  REQUIRE(decoded);
  Record copy = before;
  REQUIRE(schemacpp::apply_patch(copy, std::move(*decoded)));
  CHECK(encoded_text(copy) == encoded_text(after));
  REQUIRE(schemacpp::apply_patch(copy, schemacpp::diff(after, before)));
  CHECK(encoded_text(copy) == encoded_text(before));
}

TEST_CASE("a generated patch goes through normal application checks") {
  Checked target{};
  Checked invalid{};
  invalid.count = 0;
  invalid.data.text = "rejected";
  CHECK_FALSE(schemacpp::apply_patch(target, schemacpp::diff(target, invalid)));
  CHECK(target.data.text.empty());
  CHECK(target.count == 1);
}

TEST_CASE("diff compares raw JSON by text and floating values by C++ equality") {
  struct Reading {
    double value;
    schemacpp::Json raw;
  };
  const Reading before{0.0, {"[1]"}};
  const Reading after{-0.0, {"[ 1 ]"}};
  const auto change = schemacpp::diff(before, after);
  CHECK_FALSE(change.value);
  REQUIRE(change.raw);
  CHECK(change.raw->text == "[ 1 ]");

  const Reading nan{std::numeric_limits<double>::quiet_NaN(), {"null"}};
  const auto nonreflexive = schemacpp::diff(nan, nan);
  CHECK(nonreflexive.value.has_value());
  CHECK_FALSE(nonreflexive.raw);
  CHECK_FALSE(schemacpp::encode(nonreflexive));
}

struct CheckedWindow {
  std::string payload;
  int min{0};
  int max{10};

  [[= schemacpp::validator]] schemacpp::Status ordered() const {
    if (min > max) {
      return schemacpp::fail("min must not exceed max");
    }
    if (min < -100) {
      throw std::runtime_error("validator threw");
    }
    return {};
  }
};

TEST_CASE("built-in range checks preserve untouched buffers and roll back") {
  Checked model{};
  model.data.text.assign(4096, 'x');
  const void* const original = model.data.text.data();
  schemacpp::patch_t<Checked> patch{};
  patch.count = 2;
  REQUIRE(schemacpp::apply_patch(model, patch));
  CHECK(model.data.text.data() == original);
  patch.count = 0;
  patch.data.text.emplace(4096, 'y');
  REQUIRE_FALSE(schemacpp::apply_patch(model, std::move(patch)));
  CHECK(model.data.text.data() == original);
  CHECK(model.count == 2);
}

TEST_CASE("class validators run on a separate candidate") {
  CheckedWindow window{.payload = std::string(4096, 'p'), .min = 1, .max = 5};

  schemacpp::patch_t<CheckedWindow> valid{};
  valid.min = 3;
  REQUIRE(schemacpp::apply_patch(window, valid));
  CHECK(window.min == 3);
  CHECK(window.max == 5);
  CHECK(window.payload == std::string(4096, 'p'));

  schemacpp::patch_t<CheckedWindow> rvalue_valid{};
  rvalue_valid.max = 8;
  REQUIRE(schemacpp::apply_patch(window, std::move(rvalue_valid)));
  CHECK(window.max == 8);
  CHECK(window.payload == std::string(4096, 'p'));

  // Class validator failure rolls back both lvalue and rvalue patches.
  schemacpp::patch_t<CheckedWindow> invalid{};
  invalid.min = 20;
  invalid.payload = std::string(4096, 'q');
  CHECK_FALSE(schemacpp::apply_patch(window, invalid));
  CHECK(window.min == 3);
  CHECK(window.payload == std::string(4096, 'p'));
  CHECK_FALSE(schemacpp::apply_patch(window, std::move(invalid)));
  CHECK(window.min == 3);
  CHECK(window.payload == std::string(4096, 'p'));

  // A throwing validator also rolls back engaged fields.
  schemacpp::patch_t<CheckedWindow> throwing{};
  throwing.min = -200;
  throwing.payload = std::string(4096, 'z');
  CHECK_THROWS_AS(schemacpp::apply_patch(window, throwing), std::runtime_error);
  CHECK(window.min == 3);
  CHECK(window.payload == std::string(4096, 'p'));
}

} // namespace patch_workflows

namespace {
struct Cached {
  int x;
  [[= schemacpp::skip]] mutable int cache = 0;
  [[= schemacpp::validator]] schemacpp::Status validate() const {
    cache = x;
    if (x == -2)
      throw std::runtime_error("rejected");
    if (x < 0)
      return schemacpp::fail("negative");
    return {};
  }
};
TEST_CASE("rejected patches cannot mutate a validator cache") {
  Cached model{2, 2};
  schemacpp::patch_t<Cached> changes{};
  changes.x = -1;
  CHECK_FALSE(schemacpp::apply_patch(model, changes));
  CHECK(model.x == 2);
  CHECK(model.cache == 2);
  changes.x = -2;
  CHECK_THROWS_AS(schemacpp::apply_patch(model, std::move(changes)),
                  std::runtime_error);
  CHECK(model.x == 2);
  CHECK(model.cache == 2);
}

using Pooled = std::pmr::vector<int>;
struct ResourceModel {
  [[= schemacpp::range{.min = 0}]] int revision;
  Pooled data;
  std::optional<Pooled> more;
  std::tuple<Pooled> nested;
};
static_assert(!schemacpp::detail::safe_patch_storage<Pooled>());
static_assert(!schemacpp::detail::safe_patch_storage<std::optional<Pooled>>());
static_assert(!schemacpp::detail::safe_patch_storage<std::tuple<Pooled>>());
TEST_CASE("checked patches preserve non-propagating allocator ownership") {
  std::pmr::monotonic_buffer_resource pool;
  ResourceModel model{1, Pooled{&pool}, Pooled{&pool}, std::tuple{Pooled{&pool}}};
  model.data.push_back(1);
  schemacpp::patch_t<ResourceModel> changes{};
  changes.data.emplace().push_back(7);
  changes.more.emplace().emplace().push_back(8);
  std::get<0>(changes.nested.emplace()).push_back(9);
  REQUIRE(schemacpp::apply_patch(model, changes));
  CHECK(model.data.at(0) == 7);
  CHECK(model.data.get_allocator().resource() == &pool);
  CHECK(model.more->get_allocator().resource() == &pool);
  CHECK(std::get<0>(model.nested).get_allocator().resource() == &pool);
  changes.data->at(0) = 10;
  REQUIRE(schemacpp::apply_patch(model, std::move(changes)));
  CHECK(model.data.at(0) == 10);
  CHECK(model.data.get_allocator().resource() == &pool);
}
} // namespace
