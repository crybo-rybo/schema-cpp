#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using schemacpp::JsonKind;
using schemacpp::JsonView;

template <typename Range>
concept TemporaryIterator = requires(Range range) { std::move(range).begin(); };

[[nodiscard]] JsonView parsed_view(const std::string_view text) {
  const auto parsed = JsonView::parse(text);
  REQUIRE(parsed);
  return *parsed;
}

} // namespace

TEST_CASE("JSON predicates distinguish kinds, empty containers and scalar values") {
  CHECK(JsonView{}.is_null());
  CHECK(JsonView{}.empty());
  CHECK(parsed_view("false").is_bool());
  CHECK(parsed_view("-1").is_integer());
  CHECK(parsed_view("18446744073709551615").is_integer());
  CHECK_FALSE(parsed_view("1.0").is_integer());
  CHECK_FALSE(parsed_view("false").is_number());
  CHECK(parsed_view(R"("a")").is_string());
  CHECK(parsed_view("[]").is_array());
  CHECK(parsed_view("{}").is_object());
  for (const auto* text : {"0", "-0", "-7", "1e1", "1.5"}) {
    const auto value = parsed_view(text);
    CHECK(value.is_number());
    CHECK_FALSE(value.empty());
  }
  for (const auto* text : {"null", R"("")", "[]", "{}"}) {
    CHECK(parsed_view(text).empty());
  }
  for (const auto* text : {"false", R"(" ")", "[null]", R"({"":null})"}) {
    CHECK_FALSE(parsed_view(text).empty());
  }
}

TEST_CASE("JSON equality compares trees and preserves integer precision") {
  const auto compare = [](const std::string_view lhs, const std::string_view rhs,
                          const bool equal) {
    CAPTURE(lhs, rhs);
    const auto left = parsed_view(lhs);
    const auto right = parsed_view(rhs);
    CHECK((left == right) == equal);
    CHECK((right == left) == equal);
  };
  CHECK(JsonView{} == parsed_view("null"));
  compare(R"({"z":0,"a":3,"a":[true,null,"A",1.5]})",
          R"({"a":[true,null,"\u0041",1.50],"z":-0})", true);
  compare("[1,2]", "[2,1]", false);
  compare("[]", "{}", false);
  compare(R"({"x":0})", R"({"y":0})", false);
  compare(R"({"x":[1]})", R"({"x":[2]})", false);
  compare("false", "0", false);
  compare(R"("1")", "1.0", false);
  compare("-0", "0", true);
  compare("-0", "0.0", true);
  compare("-10", "-1e1", true);
  compare("5", "5.5", false);
  compare("-1", "18446744073709551615", false);
  compare("9007199254740993", "9007199254740992.0", false);
  compare("-9223372036854775808", "-9223372036854775808.0", true);
  compare("-9223372036854775808", "-9223372036854777856.0", false);
  compare("9223372036854775808", "9223372036854775808.0", true);
  compare("18446744073709551615", "18446744073709551616.0", false);
}

TEST_CASE("ranges keep a document alive and lend one pointer per value") {
  static_assert(std::is_trivially_copyable_v<schemacpp::JsonRef>);
  static_assert(sizeof(schemacpp::JsonRef) == sizeof(void*));
  const auto items = parsed_view(R"([{"b":[2],"a":[0],"a":[1]},{}])").elements();
  static_assert(std::ranges::forward_range<decltype(items)>);
  static_assert(std::ranges::random_access_range<decltype(items)>);
  static_assert(std::ranges::sized_range<decltype(items)>);
  static_assert(!TemporaryIterator<decltype(items)>);
  REQUIRE(items.size() == 2);
  std::string keys;
  std::int64_t total = 0;
  for (const auto item : items) {
    CHECK(item.is_object());
    CHECK(item.elements().empty());
    for (const auto [key, values] : item.members()) {
      keys += key;
      REQUIRE(values.is_array());
      CHECK(values == item.find(key));
      CHECK(values.members().empty());
      CHECK(values.at(0) == values.at_pointer("/0"));
      for (const auto value : values.elements()) {
        REQUIRE(value.is_integer());
        total += *value.integer();
      }
    }
  }
  CHECK(keys == "ab");
  CHECK(total == 3);
  auto position = items.begin();
  CHECK((*position++).depth() == 2);
  CHECK((*position).empty());
  const auto members = parsed_view(R"({"key":"a sufficiently long string"})").members();
  REQUIRE(members.size() == 1);
  static_assert(std::ranges::forward_range<decltype(members)>);
  static_assert(std::ranges::random_access_range<decltype(members)>);
  static_assert(std::ranges::sized_range<decltype(members)>);
  static_assert(!TemporaryIterator<decltype(members)>);
  CHECK((*members.begin()).second.source() == R"("a sufficiently long string")");
  CHECK((*members.begin()).second.string() == "a sufficiently long string");
  const auto owner = parsed_view("[2]");
  const auto element = [&] {
    const auto range = owner.elements();
    return *range.begin();
  }();
  CHECK(element.integer() == 2);
  CHECK(element.to_pretty_json().text == "2");
  CHECK(JsonView{}.elements().empty());
  CHECK(JsonView{}.members().empty());
}

TEST_CASE(
    "JSON Pointer follows decoded keys, escaped tokens and strict array indexes") {
  const auto root = parsed_view(
      R"({"":{"":0},"a/b":{"~":[null,"found"]},"~1":2,"%2F":3,"01":4,"ø":5})");
  CHECK(root.at_pointer("") == root);
  CHECK(JsonView{}.at_pointer("") == JsonView{});
  CHECK(root.at_pointer("/") == root.find(""));
  CHECK(root.at_pointer("//")->integer() == 0);
  CHECK(root.at_pointer("/~01")->integer() == 2);
  CHECK_FALSE(parsed_view(R"({"~2":0})").at_pointer("/~2"));
  CHECK(parsed_view(R"({"a\u0000b":6})")
            .at_pointer(std::string_view{"/a\0b", 4})
            ->integer() == 6);
  CHECK(root.at_pointer("/%2F")->integer() == 3);
  CHECK(root.at_pointer("/01")->integer() == 4);
  CHECK(root.at_pointer("/ø")->integer() == 5);
  CHECK(root.at_pointer("/a~1b/~0/0")->is_null());
  const std::array<schemacpp::PathSegment, 3> path{"a/b", "~", 1UZ};
  const auto child = root.at_pointer(schemacpp::json_pointer(path));
  REQUIRE(child);
  CHECK(child->string() == "found");
  const auto stored =
      parsed_view(R"({"items":["a retained name"]})").at_pointer("/items/0");
  REQUIRE(stored);
  CHECK(stored->string() == "a retained name");
  for (const auto* path_text :
       {"a", "#/a", "/~", "/~2", "/a/b", "/missing", "/01/anything", "/a~1b/~0/0/0"}) {
    CAPTURE(path_text);
    CHECK_FALSE(root.at_pointer(path_text));
  }
  const auto items = parsed_view("[1,2]");
  for (const auto* path_text : {"/", "/00", "/01", "/-1", "/-", "/+1", "/ 1", "/1 ",
                                "/1.0", "/2", "/18446744073709551616"}) {
    CAPTURE(path_text);
    CHECK_FALSE(items.at_pointer(path_text));
  }
}

TEST_CASE("pretty JSON adds only whitespace to the canonical spelling") {
  const auto value = parsed_view(R"({"b":{}, "a":[1.50,"a\"b\\[} ,:ø",[],{"z":-0}]})");
  const auto pretty = value.to_pretty_json();
  CHECK(pretty.text == R"({
  "a": [
    1.5,
    "a\"b\\[} ,:ø",
    [],
    {
      "z": -0
    }
  ],
  "b": {}
})");
  CHECK(schemacpp::compact_json(pretty.text) == value.to_json().text);
  CHECK(parsed_view(pretty.text) == value);
  CHECK(parsed_view("[1]").to_pretty_json(0).text == "[\n1\n]");
  CHECK(parsed_view("[1]").to_pretty_json(4).text == "[\n    1\n]");
  for (const auto* text : {"[]", "{}", "null", "1e4", R"("[]")"}) {
    const auto scalar = parsed_view(text);
    CHECK(scalar.to_pretty_json().text == scalar.to_json().text);
  }
}

TEST_CASE("the public JSON view exposes canonical scalar kinds") {
  auto document = JsonView::parse(schemacpp::Json{
      .text = R"({"bool":true,"float":1.5,"signed":-4,"text":"hi","unsigned":5})"});

  REQUIRE(document);
  REQUIRE(document->kind() == JsonKind::object);
  REQUIRE(document->size() == 5);
  CHECK(document->key_at(0) == "bool");
  CHECK(document->key_at(4) == "unsigned");
  CHECK_FALSE(document->key_at(5));

  const auto boolean = document->find("bool");
  REQUIRE(boolean);
  CHECK(boolean->kind() == JsonKind::boolean);
  CHECK(boolean->boolean() == true);
  CHECK_FALSE(boolean->string());

  const auto floating = document->find("float");
  REQUIRE(floating);
  CHECK(floating->kind() == JsonKind::number);
  CHECK(floating->number() == 1.5);

  const auto signed_integer = document->find("signed");
  REQUIRE(signed_integer);
  CHECK(signed_integer->kind() == JsonKind::signed_integer);
  CHECK(signed_integer->signed_integer() == -4);

  const auto unsigned_integer = document->find("unsigned");
  REQUIRE(unsigned_integer);
  CHECK(unsigned_integer->kind() == JsonKind::unsigned_integer);
  CHECK(unsigned_integer->unsigned_integer() == std::uint64_t{5});

  const auto text = document->find("text");
  REQUIRE(text);
  CHECK(text->kind() == JsonKind::string);
  CHECK(text->string() == "hi");
  CHECK_FALSE(text->boolean());
  CHECK_FALSE(text->integer());
  CHECK_FALSE(text->signed_integer());
  CHECK_FALSE(text->unsigned_integer());
  CHECK_FALSE(text->number());
  CHECK(text->size() == 0);
  CHECK_FALSE(text->at(0));
  CHECK_FALSE(text->key_at(0));
  CHECK_FALSE(text->value_at(0));
}

TEST_CASE("the public JSON view reads every whole number as a double") {
  const auto document =
      JsonView::parse(schemacpp::Json{.text = R"({"signed":-4,"unsigned":5})"});

  REQUIRE(document);
  const auto signed_integer = document->find("signed");
  REQUIRE(signed_integer);
  CHECK(signed_integer->number() == -4.0);

  const auto unsigned_integer = document->find("unsigned");
  REQUIRE(unsigned_integer);
  CHECK(unsigned_integer->number() == 5.0);
}

TEST_CASE("the public JSON view reads any whole number that fits int64") {
  const auto parse = [](const std::string_view text) {
    const auto document = JsonView::parse(text);
    REQUIRE(document);
    return *document;
  };

  const auto zero = parse("0");
  CHECK(zero.kind() == JsonKind::unsigned_integer);
  CHECK(zero.integer() == std::int64_t{0});
  CHECK(zero.unsigned_integer() == std::uint64_t{0});
  CHECK_FALSE(zero.signed_integer());

  const auto positive = parse("5");
  CHECK(positive.kind() == JsonKind::unsigned_integer);
  CHECK(positive.integer() == std::int64_t{5});
  CHECK(positive.unsigned_integer() == std::uint64_t{5});
  CHECK_FALSE(positive.signed_integer());

  const auto negative = parse("-5");
  CHECK(negative.kind() == JsonKind::signed_integer);
  CHECK(negative.integer() == std::int64_t{-5});
  CHECK(negative.signed_integer() == std::int64_t{-5});
  CHECK_FALSE(negative.unsigned_integer());

  const auto max_int64 = parse("9223372036854775807");
  CHECK(max_int64.kind() == JsonKind::unsigned_integer);
  CHECK(max_int64.integer() == std::numeric_limits<std::int64_t>::max());
  CHECK(max_int64.unsigned_integer() ==
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()));
  CHECK_FALSE(max_int64.signed_integer());

  const auto min_int64 = parse("-9223372036854775808");
  CHECK(min_int64.kind() == JsonKind::signed_integer);
  CHECK(min_int64.integer() == std::numeric_limits<std::int64_t>::min());
  CHECK(min_int64.signed_integer() == std::numeric_limits<std::int64_t>::min());
  CHECK_FALSE(min_int64.unsigned_integer());
}

TEST_CASE("the public JSON view returns empty from integer() when out of range or not "
          "a whole number") {
  const auto parse = [](const std::string_view text) {
    const auto document = JsonView::parse(text);
    REQUIRE(document);
    return *document;
  };

  const auto past_int64_max = parse("9223372036854775808");
  CHECK(past_int64_max.kind() == JsonKind::unsigned_integer);
  CHECK(past_int64_max.unsigned_integer() == std::uint64_t{9223372036854775808ULL});
  CHECK_FALSE(past_int64_max.integer());
  CHECK_FALSE(past_int64_max.signed_integer());

  const auto max_uint64 = parse("18446744073709551615");
  CHECK(max_uint64.kind() == JsonKind::unsigned_integer);
  CHECK(max_uint64.unsigned_integer() == std::numeric_limits<std::uint64_t>::max());
  CHECK_FALSE(max_uint64.integer());
  CHECK_FALSE(max_uint64.signed_integer());

  for (const std::string_view text :
       {"1.5", "1.0", "-0", R"("5")", "true", "null", "[]", "{}"}) {
    CAPTURE(text);
    const auto view = parse(text);
    CHECK_FALSE(view.integer());
    CHECK_FALSE(view.signed_integer());
    CHECK_FALSE(view.unsigned_integer());
  }

  CHECK_FALSE(JsonView{}.integer());
}

TEST_CASE("the public JSON view visits object keys and values in lexicographic order") {
  const auto document = JsonView::parse(
      R"({"z":{"inner":[1,2]},"a":1,"b":true,"a":"last","m":[null,-3]})");

  REQUIRE(document);
  REQUIRE(document->kind() == JsonKind::object);
  REQUIRE(document->size() == 4);
  CHECK(document->key_at(0) == "a");
  CHECK(document->key_at(1) == "b");
  CHECK(document->key_at(2) == "m");
  CHECK(document->key_at(3) == "z");
  CHECK_FALSE(document->key_at(4));
  CHECK_FALSE(document->value_at(4));
  CHECK_FALSE(document->value_at(std::size_t{1} << 40U));

  for (std::size_t index = 0; index < document->size(); ++index) {
    CAPTURE(index);
    const auto key = document->key_at(index);
    const auto by_index = document->value_at(index);
    REQUIRE(key);
    REQUIRE(by_index);
    const auto by_name = document->find(*key);
    REQUIRE(by_name);
    CHECK(by_index->kind() == by_name->kind());
    CHECK(by_index->to_json().text == by_name->to_json().text);
  }
  // Duplicate key kept the last occurrence.
  CHECK(document->value_at(0)->string() == "last");
  CHECK(document->value_at(1)->boolean() == true);
  CHECK(document->value_at(2)->at(1)->integer() == std::int64_t{-3});
  CHECK(document->value_at(3)->find("inner")->at(0)->integer() == std::int64_t{1});
}

TEST_CASE(
    "the public JSON view value_at() returns empty for empty objects and non-objects") {
  for (const std::string_view text :
       {"{}", "[1,2]", R"("text")", "42", "-7", "1.5", "true", "null"}) {
    CAPTURE(text);
    const auto document = JsonView::parse(text);
    REQUIRE(document);
    CHECK_FALSE(document->value_at(0));
  }
  CHECK_FALSE(JsonView{}.value_at(0));
}

TEST_CASE("a child view from value_at() outlives its parent view") {
  auto document = JsonView::parse(R"({"b":[10,20],"a":{"nested":"kept"}})");
  REQUIRE(document);
  const auto first = document->value_at(0);
  const auto second = document->value_at(1);
  REQUIRE(first);
  REQUIRE(second);

  document = std::unexpected(schemacpp::Error{});

  CHECK(first->kind() == JsonKind::object);
  CHECK(first->key_at(0) == "nested");
  CHECK(first->value_at(0)->string() == "kept");
  CHECK(second->kind() == JsonKind::array);
  CHECK(second->at(0)->integer() == std::int64_t{10});
  CHECK(second->at(1)->integer() == std::int64_t{20});
}

TEST_CASE("the public JSON view visits object keys in lexicographic order") {
  const auto document = JsonView::parse(schemacpp::Json{.text = R"({"b":1,"a":2})"});

  REQUIRE(document);
  REQUIRE(document->size() == 2);
  CHECK(document->key_at(0) == "a");
  CHECK(document->key_at(1) == "b");
  CHECK_FALSE(document->key_at(2));
}

TEST_CASE("the public JSON view finds members of a nested object") {
  const auto document = JsonView::parse(
      schemacpp::Json{.text = R"({"outer":{"inner":{"leaf":"found"}},"other":1})"});

  REQUIRE(document);
  const auto outer = document->find("outer");
  REQUIRE(outer);
  const auto inner = outer->find("inner");
  REQUIRE(inner);
  const auto leaf = inner->find("leaf");
  REQUIRE(leaf);
  CHECK(leaf->string() == "found");
  CHECK_FALSE(inner->find("missing"));
  CHECK_FALSE(leaf->find("leaf"));
}

TEST_CASE("the public JSON view rejects an out-of-range array index") {
  const auto document = JsonView::parse(schemacpp::Json{.text = R"([10,20])"});

  REQUIRE(document);
  REQUIRE(document->kind() == JsonKind::array);
  REQUIRE(document->size() == 2);
  const auto first = document->at(0);
  REQUIRE(first);
  CHECK(first->unsigned_integer() == std::uint64_t{10});
  CHECK_FALSE(document->at(2));
  CHECK_FALSE(document->at(std::size_t{1} << 40U));
}

TEST_CASE("the public JSON view retains nested document lifetime") {
  auto document =
      JsonView::parse(schemacpp::Json{.text = R"({"items":[null,{"name":"kept"}]})"});

  REQUIRE(document);
  auto items = document->find("items");
  REQUIRE(items);
  REQUIRE(items->kind() == JsonKind::array);
  REQUIRE(items->size() == 2);

  document = std::unexpected(schemacpp::Error{});

  const auto null_value = items->at(0);
  REQUIRE(null_value);
  CHECK(null_value->kind() == JsonKind::null);

  const auto object = items->at(1);
  REQUIRE(object);
  const auto name = object->find("name");
  REQUIRE(name);
  CHECK(name->string() == "kept");
  CHECK_FALSE(items->at(2));
  CHECK_FALSE(items->key_at(0));
  CHECK_FALSE(items->find("name"));
}

TEST_CASE("an empty public JSON view is safely inspectable") {
  const JsonView view{};

  CHECK(view.kind() == JsonKind::null);
  CHECK_FALSE(view.boolean());
  CHECK_FALSE(view.integer());
  CHECK_FALSE(view.signed_integer());
  CHECK_FALSE(view.unsigned_integer());
  CHECK_FALSE(view.number());
  CHECK_FALSE(view.string());
  CHECK(view.size() == 0);
  CHECK_FALSE(view.at(0));
  CHECK_FALSE(view.key_at(0));
  CHECK_FALSE(view.value_at(0));
  CHECK_FALSE(view.find("anything"));
  CHECK(view.depth() == 0);
  CHECK(view.source() == "null");
  CHECK(view.to_json().text == "null");
}

TEST_CASE("the public JSON view knows how deep its value nests") {
  const auto depth = [](const std::string_view text) {
    const auto document = JsonView::parse(text);
    REQUIRE(document);
    return document->depth();
  };
  const auto nest = [](const std::size_t levels) {
    return std::string(levels, '[') + std::string(levels, ']');
  };

  CHECK(depth("0") == 0);
  CHECK(depth(R"("[[]]")") == 0);
  CHECK(depth("[]") == 1);
  CHECK(depth("{}") == 1);
  // The last member of a key replaces the earlier one, which nests deeper.
  CHECK(depth(R"({"a":[[[0]]],"a":0})") == 1);

  const auto document = JsonView::parse(R"({"a":[[0]],"b":0})");
  REQUIRE(document);
  CHECK(document->depth() == 3);
  CHECK(document->find("a")->depth() == 2);
  CHECK(document->find("b")->depth() == 0);

  CHECK(schemacpp::max_json_depth == 256);
  CHECK(depth(nest(256)) == schemacpp::max_json_depth);
  CHECK_FALSE(JsonView::parse(nest(257)));
}

TEST_CASE("the public JSON view rejects malformed input") {
  const auto document = JsonView::parse(schemacpp::Json{.text = "{"});

  REQUIRE_FALSE(document);
  // A fixed phrase and a position in the input: the model may see it too.
  CHECK(document.error().message ==
        "JSON text is not valid: unexpected end of input at line 1, column 2");
  CHECK(document.error().model_message == document.error().message);
  CHECK(document.error().issues.empty());
}

TEST_CASE("the public JSON view parses JSON text in each form it is held in") {
  const auto read = [](const schemacpp::Result<JsonView>& document) {
    REQUIRE(document);
    return document->find("a")->unsigned_integer();
  };
  schemacpp::Json json{.text = R"({"a":1})"};
  const schemacpp::Json& const_json = json;
  std::string text = R"({"a":2})";
  const std::string_view view = R"({"a":3})";
  const char* const pointer = R"({"a":4})";

  CHECK(read(JsonView::parse(json)) == std::uint64_t{1});
  CHECK(read(JsonView::parse(const_json)) == std::uint64_t{1});
  CHECK(read(JsonView::parse(schemacpp::Json{.text = R"({"a":1})"})) ==
        std::uint64_t{1});
  CHECK(read(JsonView::parse(text)) == std::uint64_t{2});
  CHECK(read(JsonView::parse(std::string{R"({"a":2})"})) == std::uint64_t{2});
  CHECK(read(JsonView::parse(view)) == std::uint64_t{3});
  CHECK(read(JsonView::parse(pointer)) == std::uint64_t{4});
  CHECK(read(JsonView::parse(R"({"a":5})")) == std::uint64_t{5});
}

TEST_CASE("the public JSON view parses exactly the viewed text") {
  const std::string_view text = R"([1,2] and more)";

  const auto document = JsonView::parse(text.substr(0, 5));
  REQUIRE(document);
  CHECK(document->size() == 2);
  CHECK_FALSE(JsonView::parse(text));
  CHECK_FALSE(JsonView::parse(std::string_view{"1\0", 2}));

  const auto empty = JsonView::parse(std::string_view{});
  REQUIRE_FALSE(empty);
  CHECK(empty.error().message ==
        "JSON text is not valid: empty input at line 1, column 1");
  CHECK(empty.error().model_message == empty.error().message);

  // A position is counted within the viewed text, not the buffer it lies in.
  const auto trailing = JsonView::parse(text.substr(1));
  REQUIRE_FALSE(trailing);
  CHECK(trailing.error().message ==
        "JSON text is not valid: unexpected text after the value at line 1, column 2");
}

TEST_CASE("the public JSON view does not refer to the text it was parsed from") {
  // The text is too long for the small-string buffer, so a view that kept
  // pointing into it would read freed memory.
  const auto document = [] {
    const std::string text =
        R"(  {"key":["a value longer than the small buffer", 1.50]}  )";
    return JsonView::parse(text);
  }();

  REQUIRE(document);
  CHECK(document->source() ==
        R"({"key":["a value longer than the small buffer", 1.50]})");
  CHECK(document->key_at(0) == "key");
  const auto list = document->find("key");
  REQUIRE(list);
  CHECK(list->source() == R"(["a value longer than the small buffer", 1.50])");
  CHECK(list->at(0)->string() == "a value longer than the small buffer");
  CHECK(list->at(0)->source() == R"("a value longer than the small buffer")");
  CHECK(list->at(1)->source() == "1.50");
}

TEST_CASE("JsonView::source() preserves the original text of every JSON kind") {
  constexpr std::string_view raw =
      " \t\n{ \"z\" : [ null , true , false , -42 , 99 , 1.50 , 1e2 , -0 , "
      "123456789012345678901234567890 , 0.10000000000000000001 , "
      "\"\\u0041\\/\\n\" , \"\" ] , \"dup\" : 1.00 , \"dup\" : 2.50 }\r\n ";

  const auto document = JsonView::parse(raw);
  REQUIRE(document);

  constexpr std::string_view trimmed =
      "{ \"z\" : [ null , true , false , -42 , 99 , 1.50 , 1e2 , -0 , "
      "123456789012345678901234567890 , 0.10000000000000000001 , "
      "\"\\u0041\\/\\n\" , \"\" ] , \"dup\" : 1.00 , \"dup\" : 2.50 }";
  CHECK(document->source() == trimmed);

  const auto array = document->find("z");
  REQUIRE(array);
  CHECK(array->source() == "[ null , true , false , -42 , 99 , 1.50 , 1e2 , -0 , "
                           "123456789012345678901234567890 , 0.10000000000000000001 , "
                           "\"\\u0041\\/\\n\" , \"\" ]");
  CHECK(array->at(0)->source() == "null");
  CHECK(array->at(1)->source() == "true");
  CHECK(array->at(2)->source() == "false");
  CHECK(array->at(3)->source() == "-42");
  CHECK(array->at(4)->source() == "99");
  CHECK(array->at(5)->source() == "1.50");
  CHECK(array->at(6)->source() == "1e2");
  CHECK(array->at(7)->source() == "-0");
  CHECK(array->at(8)->source() == "123456789012345678901234567890");
  CHECK(array->at(9)->source() == "0.10000000000000000001");
  CHECK(array->at(10)->source() == R"("\u0041\/\n")");
  CHECK(array->at(10)->string() == "A/\n");
  CHECK(array->at(11)->source() == R"("")");
  CHECK(array->at(11)->string() == "");

  // Duplicate keys keep the last occurrence's value and source, while the
  // enclosing object's source keeps the full original object text.
  const auto dup = document->find("dup");
  REQUIRE(dup);
  CHECK(dup->number() == 2.5);
  CHECK(dup->source() == "2.50");
}

TEST_CASE("a child view's source() stays valid after the parent view is destroyed") {
  const auto child = [] {
    const auto document = JsonView::parse(
        std::string{R"( { "nested" : { "b" : 1.50 , "a" : "\u0041" } } )"});
    REQUIRE(document);
    return *document->find("nested");
  }();

  CHECK(child.source() == R"({ "b" : 1.50 , "a" : "\u0041" })");
  CHECK(child.find("b")->source() == "1.50");
  CHECK(child.find("a")->source() == R"("\u0041")");
  CHECK(child.find("a")->string() == "A");
}

TEST_CASE("escape_json_string quotes and escapes control characters") {
  CHECK(schemacpp::escape_json_string(
            std::string_view{"quote\" slash\\\b\f\n\r\t\x01"}) ==
        R"("quote\" slash\\\b\f\n\r\t\u0001")");
  CHECK(schemacpp::escape_json_string("") == R"("")");
}

TEST_CASE("escape_json_string passes non-ASCII UTF-8 bytes through unescaped") {
  const std::string value = "caf\xc3\xa9 \xe2\x9c\x93";

  CHECK(schemacpp::escape_json_string(value) == "\"" + value + "\"");
}

TEST_CASE("JsonRef supports indexed member access, random-access iteration, view "
          "equality, to_json_into, and to_string(JsonKind)") {
  static_assert(schemacpp::to_string(JsonKind::null) == "null");
  static_assert(schemacpp::to_string(JsonKind::boolean) == "boolean");
  static_assert(schemacpp::to_string(JsonKind::signed_integer) == "signed_integer");
  static_assert(schemacpp::to_string(JsonKind::unsigned_integer) == "unsigned_integer");
  static_assert(schemacpp::to_string(JsonKind::number) == "number");
  static_assert(schemacpp::to_string(JsonKind::string) == "string");
  static_assert(schemacpp::to_string(JsonKind::array) == "array");
  static_assert(schemacpp::to_string(JsonKind::object) == "object");
  static_assert(schemacpp::to_string(static_cast<JsonKind>(255)).empty());

  const auto doc = parsed_view(R"([{"b":2,"a":1},{"c":3}])");
  const auto elems = doc.elements();
  auto it = elems.begin();
  CHECK(elems.end() - it == 2);
  CHECK(it < elems.end());
  CHECK((it + 1)[0] == *doc.at(1));
  CHECK((1 + it) - 1 == it);
  auto last = elems.end();
  --last;
  CHECK((*last).key_at(0) == "c");
  CHECK((*last).value_at(0)->integer() == 3);
  CHECK_FALSE((*last).key_at(1));
  CHECK_FALSE((*last).value_at(1));
  CHECK_FALSE(it[0].key_at(2));

  const auto first_view = doc.at(0).value();
  const auto first_ref = it[0];
  CHECK(first_view == first_ref);
  CHECK(first_ref == first_view);
  CHECK(first_view != it[1]);
  CHECK(it[1] != first_view);

  std::string buffer{"prefix:"};
  first_ref.to_json_into(buffer);
  CHECK(buffer == R"(prefix:{"a":1,"b":2})");
  buffer.clear();
  doc.to_json_into(buffer);
  CHECK(buffer == R"([{"a":1,"b":2},{"c":3}])");
}

TEST_CASE("JsonView shared ownership is thread-safe across concurrent copies") {
  auto root = parsed_view(R"({"items":[1,2,3],"nested":{"k":"value"}})");
  std::vector<std::thread> workers;
  workers.reserve(4);
  for (int t = 0; t < 4; ++t) {
    workers.emplace_back([root] {
      for (int i = 0; i < 200; ++i) {
        JsonView copy = root;
        const auto items = copy.find("items");
        REQUIRE(items);
        CHECK(items->size() == 3);
        const auto nested = copy.find("nested");
        REQUIRE(nested);
        CHECK(nested->find("k")->string() == "value");
        JsonView moved = std::move(copy);
        CHECK(moved.size() == 2);
      }
    });
  }
  root = JsonView{};
  for (auto& worker : workers) {
    worker.join();
  }
}
