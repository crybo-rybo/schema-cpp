// Throughput of the JSON core, the reflected codec, and bound tool calls on one
// representative document: a conversation of tagged content blocks, strings,
// whole and fractional numbers, enums, optionals, and opaque JSON payloads. It
// is read in two spellings: canonical, as Scrydantic writes it, and as another
// writer might send it, with keys out of order and spaces between tokens, which
// is the text that makes the parser sort.
//
// Numbers are only meaningful from an optimized build:
//
//   cmake --preset release && cmake --build --preset release
//   build/release/tests/scrydantic_benchmarks
//
// Catch2's benchmark options apply, such as --benchmark-samples 200, and a
// test name or tag selects a subset: [json], [codec], or [tools].

#include <algorithm>
#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <print>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace bench {

thread_local std::size_t allocations{};

struct[[= scrydantic::tag{"text"}]] Text {
  std::string text{};
};

struct[[= scrydantic::tag{"tool_call"}]] ToolCall {
  scrydantic::Json arguments{};
  std::string id{};
  std::string name{};
};

struct[[= scrydantic::tag{"tool_result"}]] ToolResult {
  bool is_error{};
  scrydantic::Json result{};
  std::string tool_call_id{};
};

using Block = std::variant<Text, ToolCall, ToolResult>;

enum class Role : std::uint8_t {
  user,
  assistant,
};

struct Message {
  std::vector<Block> content{};
  Role role{};
  std::optional<double> temperature{};
  std::uint64_t tokens{};
};

struct Conversation {
  std::vector<Message> messages{};
  std::string system_prompt{};
  std::uint64_t version{};
};

struct Point {
  std::int32_t x{};
  std::int32_t y{};
};

struct Route {
  std::vector<Point> points{};
  std::string name{};
};

[[nodiscard]] Conversation make_conversation(const std::size_t count) {
  Conversation conversation{.system_prompt = "You are a careful assistant.",
                            .version = 3};
  for (std::size_t index = 0; index < count; ++index) {
    const auto id = "call_" + std::to_string(index);
    conversation.messages.push_back(Message{
        .content = {Text{.text = "Please look up the forecast for day " +
                                 std::to_string(index) + ", with \"quotes\"."},
                    ToolCall{.arguments = {.text = R"({"city":"Lisbon","days":3})"},
                             .id = id,
                             .name = "forecast"},
                    ToolResult{.result = {.text = R"({"high":21.5,"low":14})"},
                               .tool_call_id = id}},
        .role = index % 2 == 0 ? Role::user : Role::assistant,
        .temperature = 0.25 * static_cast<double>(index % 4),
        .tokens = 1000 + index,
    });
  }
  return conversation;
}

} // namespace bench

namespace bench_tools {

[[= scrydantic::tool{"Add two integers"}]] inline std::int64_t add(std::int64_t left,
                                                                   std::int64_t right) {
  return left + right;
}

[[= scrydantic::tool{"Reverse a route"}]] inline bench::Route
    reverse(bench::Route route) {
  return bench::Route{.points = {route.points.rbegin(), route.points.rend()},
                      .name = route.name};
}

} // namespace bench_tools

namespace {

// 100 messages of three blocks each: about 33 KB of canonical JSON.
constexpr std::size_t message_count = 100;

[[nodiscard]] const scrydantic::Json& conversation_text() {
  static const auto text =
      scrydantic::encode(bench::make_conversation(message_count)).value();
  return text;
}

// Appends the value `view` shows with each object's members in reverse key
// order and a space after every ':' and ','.
void append_unordered(std::string& text, const scrydantic::JsonView& view) {
  switch (view.kind()) {
  case scrydantic::JsonKind::object:
    text += '{';
    for (std::size_t index = view.size(); index > 0; --index) {
      const auto key = *view.key_at(index - 1);
      text += scrydantic::escape_json_string(key) + ": ";
      append_unordered(text, *view.find(key));
      text += index > 1 ? ", " : "";
    }
    text += '}';
    break;
  case scrydantic::JsonKind::array:
    text += '[';
    for (std::size_t index = 0; index < view.size(); ++index) {
      text += index > 0 ? ", " : "";
      append_unordered(text, *view.at(index));
    }
    text += ']';
    break;
  default:
    text += view.to_json().text;
    break;
  }
}

// The conversation as a writer that neither sorts keys nor omits whitespace
// spells it.
[[nodiscard]] const scrydantic::Json& unordered_conversation_text() {
  static const scrydantic::Json text = [] {
    scrydantic::Json unordered{};
    append_unordered(unordered.text,
                     scrydantic::JsonView::parse(conversation_text()).value());
    return unordered;
  }();
  return text;
}

// Only one operation counts, after setup and before checking the result. The
// driver runs the allocation executable with --skip-benchmarks and reads the
// tab-separated records from stdout separately from Catch2's report.
void measure(const std::string& name, const std::size_t bytes, auto operation,
             auto check) {
  {
    CAPTURE(name);
    const auto before = bench::allocations;
    const auto result = operation();
    const auto calls = bench::allocations - before;
    REQUIRE(check(result));
    if (std::getenv("SCRYDANTIC_COUNTS") != nullptr) {
      std::println("{}\t{}\t{}", name, bytes, calls);
    }
  }
  BENCHMARK(std::string{name}) { return operation(); };
}

struct Plain {
  double x;
};

struct Constrained {
  [[= scrydantic::range{.min = 0, .max = 100}]] double x;
};

constexpr std::size_t number_count = 1000;

std::string repeated_array(const std::string_view element) {
  std::string text{"["};
  for (std::size_t i = 0; i < number_count; ++i) {
    if (i != 0) {
      text += ',';
    }
    text += element;
  }
  return text + ']';
}

template <typename Row> void numbers(const std::string& name, const bool quoted) {
  const auto text = repeated_array(quoted ? R"({"x":"2.75"})" : R"({"x":2.75})");
  const auto view = scrydantic::JsonView::parse(text).value();
  const scrydantic::DecodeOptions options{.coerce_scalars = quoted};
  const auto check = [](const auto& rows) {
    return rows && rows->size() == number_count &&
           std::ranges::all_of(*rows, [](const Row& row) { return row.x == 2.75; });
  };
  measure(
      name + ", text", text.size(),
      [&] { return scrydantic::decode<std::vector<Row>>(text, options); }, check);
  measure(
      name + ", view", text.size(),
      [&] { return scrydantic::decode<std::vector<Row>>(view, options); }, check);
}

struct Record {
  std::string text;
};

struct Checked {
  std::string text;
  [[= scrydantic::range{.min = 0}]] int revision;
};

void replacement(const std::string& name, const std::size_t size) {
  scrydantic::patch_t<Record> patch{};
  patch.text = std::string(size, 'x');
  measure(
      name, size,
      [&] {
        Record empty{};
        scrydantic::apply_patch(empty, patch).value();
        return empty;
      },
      [&](const auto& value) { return value.text == *patch.text; });
}

enum class Code : std::uint8_t {
  c00,
  c01,
  c02,
  c03,
  c04,
  c05,
  c06,
  c07,
  c08,
  c09,
  c10,
  c11,
  c12,
  c13,
  c14,
  c15,
  c16,
  c17,
  c18,
  c19,
  c20,
  c21,
  c22,
  c23,
  c24,
  c25,
  c26,
  c27,
  c28,
  c29,
  c30,
  c31,
  c32,
  c33,
  c34,
  c35,
  c36,
  c37,
  c38,
  c39,
  c40,
  c41,
  c42,
  c43,
  c44,
  c45,
  c46,
  c47,
  c48,
  c49,
  c50,
  c51,
  c52,
  c53,
  c54,
  c55,
  c56,
  c57,
  c58,
  c59,
  c60,
  c61,
  c62,
  c63
};

struct Wide {
  int f63, f62, f61, f60, f59, f58, f57, f56, f55, f54, f53, f52, f51, f50, f49, f48,
      f47, f46, f45, f44, f43, f42, f41, f40, f39, f38, f37, f36, f35, f34, f33, f32,
      f31, f30, f29, f28, f27, f26, f25, f24, f23, f22, f21, f20, f19, f18, f17, f16,
      f15, f14, f13, f12, f11, f10, f09, f08, f07, f06, f05, f04, f03, f02, f01, f00;
};

} // namespace

TEST_CASE("JSON core", "[json]") {
  const auto& text = conversation_text();
  const auto& unordered = unordered_conversation_text();
  const auto check = [&](const auto& view) {
    return view && view->to_json().text == text.text;
  };
  measure(
      "JsonView::parse", text.text.size(),
      [&] { return scrydantic::JsonView::parse(text); }, check);
  measure(
      "is_valid_json", text.text.size(),
      [&] { return scrydantic::is_valid_json(text.text); },
      [](bool valid) { return valid; });
  measure(
      "JsonView::parse and to_json", text.text.size(),
      [&] { return scrydantic::JsonView::parse(text).value().to_json(); },
      [&](const auto& json) { return json.text == text.text; });
  measure(
      "JsonView::parse, keys out of order", unordered.text.size(),
      [&] { return scrydantic::JsonView::parse(unordered); }, check);
}

TEST_CASE("reflected codec", "[codec]") {
  const auto conversation = bench::make_conversation(message_count);
  const auto& text = conversation_text();
  const auto view = scrydantic::JsonView::parse(text).value();
  const auto& unordered = unordered_conversation_text();
  const auto encoded = [&](const auto& json) {
    return json && json->text == text.text;
  };
  const auto decoded = [&](const auto& value) {
    return value && value->messages.size() == message_count &&
           encoded(scrydantic::encode(*value));
  };
  measure(
      "encode (canonical)", text.text.size(),
      [&] { return scrydantic::encode(conversation); }, encoded);
  measure(
      "encode_verbatim", text.text.size(),
      [&] { return scrydantic::encode_verbatim(conversation); }, encoded);
  std::string buffer{};
  buffer.reserve(text.text.size());
  const auto appended = [&](const auto& status) {
    return status && buffer == text.text;
  };
  measure(
      "encode_into", text.text.size(),
      [&] {
        buffer.clear();
        return scrydantic::encode_into(conversation, buffer);
      },
      appended);
  measure(
      "encode_verbatim_into", text.text.size(),
      [&] {
        buffer.clear();
        return scrydantic::encode_verbatim_into(conversation, buffer);
      },
      appended);
  measure(
      "decode from text", text.text.size(),
      [&] { return scrydantic::decode<bench::Conversation>(text); }, decoded);
  measure(
      "decode from a parsed view", text.text.size(),
      [&] { return scrydantic::decode<bench::Conversation>(view); }, decoded);
  measure(
      "decode from text, keys out of order", unordered.text.size(),
      [&] { return scrydantic::decode<bench::Conversation>(unordered); }, decoded);
}

TEST_CASE("bound tool calls", "[tools]") {
  const auto tools = scrydantic::bind<^^bench_tools>();
  REQUIRE(tools.size() == 2);
  const auto& add = tools[0].invoke;
  const auto& reverse = tools[1].invoke;
  const scrydantic::Json simple{.text = R"({"left":40,"right":2})"};
  const scrydantic::Json route{
      .text =
          R"({"name":"loop","points":[{"x":1,"y":2},{"x":3,"y":4},{"x":5,"y":6}]})"};
  const auto sum = [](const auto& json) { return json && json->text == "42"; };
  const auto reversed = [](const auto& json) {
    return json &&
           json->text ==
               R"({"name":"loop","points":[{"x":5,"y":6},{"x":3,"y":4},{"x":1,"y":2}]})";
  };
  measure(
      "synthesized arguments", simple.text.size(), [&] { return add(simple.text); },
      sum);
  measure(
      "aggregate arguments and result", route.text.size(),
      [&] { return reverse(route.text); }, reversed);

  // The host already has the arguments as part of a larger document.
  const auto message = scrydantic::JsonView::parse(
                           R"({"calls":[{"name":"add","arguments":)" + simple.text +
                           R"(},{"name":"reverse","arguments":)" + route.text + "}]}")
                           .value();
  const auto calls = message.find("calls").value();
  const auto add_arguments = calls.at(0).value().find("arguments").value();
  const auto reverse_arguments = calls.at(1).value().find("arguments").value();
  measure(
      "synthesized, from a view", simple.text.size(),
      [&] { return add(add_arguments); }, sum);
  measure(
      "synthesized, view written out", simple.text.size(),
      [&] { return add(add_arguments.to_json()); }, sum);
  measure(
      "aggregate, from a view", route.text.size(),
      [&] { return reverse(reverse_arguments); }, reversed);
  measure(
      "aggregate, view written out", route.text.size(),
      [&] { return reverse(reverse_arguments.to_json()); }, reversed);
}

TEST_CASE("scalar controls and failures", "[codec][numbers]") {
  numbers<Plain>("native plain", false);
  numbers<Plain>("quoted plain", true);
  numbers<Constrained>("native constrained", false);
  numbers<Constrained>("quoted constrained", true);

  const auto bad = repeated_array(R"({"x":null})");
  const auto view = scrydantic::JsonView::parse(bad).value();
  const auto capped = [](const auto& result) {
    return !result && result.error().issues.size() == scrydantic::max_issues &&
           result.error().issues.back().kind == scrydantic::IssueKind::wrong_type;
  };
  measure(
      "issue cap, text", bad.size(),
      [&] { return scrydantic::decode<std::vector<Constrained>>(bad); }, capped);
  measure(
      "issue cap, view", bad.size(),
      [&] { return scrydantic::decode<std::vector<Constrained>>(view); }, capped);
}

TEST_CASE("patch replacements", "[codec][patch]") {
  constexpr auto large = 256UZ * 1024;
  replacement("small replacement", 8);
  replacement("large replacement", large);

  // Alternate two revisions so that every timed edit changes the value, as the
  // allocation sample's does. An unchanged-value shortcut cannot skew it.
  Checked value{std::string(large, 'x'), 0};
  std::array<scrydantic::patch_t<Checked>, 2> patches{};
  patches[0].revision = 1;
  patches[1].revision = 2;
  for (const auto& patch : patches) {
    REQUIRE(scrydantic::apply_patch(value, patch));
    REQUIRE(value.revision == *patch.revision);
  }
  std::size_t next = 0;
  measure(
      "scalar edit, large checked model", large,
      [&] {
        const auto& patch = patches[next];
        next ^= 1U;
        return scrydantic::apply_patch(value, patch);
      },
      [&](const auto& status) {
        return status && value.revision == 1 && value.text.size() == large;
      });
}

TEST_CASE("enum lookup", "[codec][enum]") {
  const auto text = repeated_array(R"("c63")");
  const auto view = scrydantic::JsonView::parse(text).value();
  measure(
      "enum 64, last name, view", text.size(),
      [&] { return scrydantic::decode<std::vector<Code>>(view); },
      [](const auto& values) {
        return values && values->size() == number_count &&
               std::ranges::all_of(*values,
                                   [](Code code) { return code == Code::c63; });
      });
}

TEST_CASE("wide object", "[codec][wide]") {
  std::string text{"{"};
  for (int index = 0; index < 64; ++index) {
    if (index != 0) {
      text += ',';
    }
    text += std::format(R"("f{:02}":{})", index, index);
  }
  text += '}';
  const auto view = scrydantic::JsonView::parse(text).value();
  const auto row = scrydantic::decode<Wide>(view).value();
  const auto encoded = [&](const auto& json) { return json && json->text == text; };
  const auto decoded = [&](const auto& value) {
    return value && encoded(scrydantic::encode(*value));
  };
  measure("wide encode", text.size(), [&] { return scrydantic::encode(row); }, encoded);
  measure(
      "wide decode, text", text.size(), [&] { return scrydantic::decode<Wide>(text); },
      decoded);
  measure(
      "wide decode, view", text.size(), [&] { return scrydantic::decode<Wide>(view); },
      decoded);
}
