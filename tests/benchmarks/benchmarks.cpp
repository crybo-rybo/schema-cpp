// Throughput, allocation, and stack benchmarks for the JSON core, reflected
// codec, schemas, patches, and bound tools across small, medium, large, binary,
// nested, and malformed workloads.
//
// Numbers are only meaningful from an optimized build:
//
//   cmake --preset release && cmake --build --preset release
//   build/release/tests/schemacpp_benchmarks
//
// Catch2's benchmark options apply, such as --benchmark-samples 200, and a
// test name or tag selects a subset: [json], [codec], [tools], [mcp], [binary],
// [nested], [patch], [schema], or [errors].

#include "bench_metrics.hpp"

#include <algorithm>
#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace bench {

struct[[= schemacpp::tag{"text"}]] Text {
  std::string text{};
};

struct[[= schemacpp::tag{"tool_call"}]] ToolCall {
  schemacpp::Json arguments{};
  std::string id{};
  std::string name{};
};

struct[[= schemacpp::tag{"tool_result"}]] ToolResult {
  bool is_error{};
  schemacpp::Json result{};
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

class ByteBlob {
public:
  ByteBlob() = default;
  explicit ByteBlob(std::vector<std::byte> bytes) : data_{std::move(bytes)} {}
  [[nodiscard]] const std::vector<std::byte>& data() const noexcept { return data_; }
  [[nodiscard]] bool operator==(const ByteBlob&) const = default;

private:
  std::vector<std::byte> data_{};
};

struct BinaryArtifact {
  std::string content_type{};
  std::string id{};
  ByteBlob payload{};
};

struct Base64Artifact {
  std::string content_type{};
  std::string id{};
  std::string payload{};
};

struct Metadata {
  [[= schemacpp::alias{"owner_name"}]] std::string owner{};
  [[= schemacpp::length{.min = 1, .max = 64}]] std::string region{};
  std::uint32_t revision{};
  [[nodiscard]] bool operator==(const Metadata&) const = default;
};

struct[[= schemacpp::tag{"http"}]] HttpStep {
  [[= schemacpp::length{.min = 1, .max = 256}]] std::string url{};
  [[= schemacpp::range{.min = 100, .max = 60000}]] std::int32_t timeout_ms{5000};
  [[nodiscard]] bool operator==(const HttpStep&) const = default;
};

struct[[= schemacpp::tag{"script"}]] ScriptStep {
  std::string command{};
  std::vector<std::string> args{};
  [[nodiscard]] bool operator==(const ScriptStep&) const = default;
};

using Step = std::variant<HttpStep, ScriptStep>;

struct[[ = schemacpp::rename_all{schemacpp::camel_case}, = schemacpp::skip_null ]]
    WorkflowConfig {
  [[= schemacpp::flatten]] Metadata metadata{};
  [[= schemacpp::length{.min = 1, .max = 128}]] std::string workflow_name{};
  std::optional<std::string> description{};
  [[= schemacpp::range{.min = 1, .max = 100}]] std::int32_t max_retries{3};
  [[= schemacpp::items{.min = 1, .max = 128}]] std::vector<Step> steps{};
  [[= schemacpp::properties{.max = 64}]] std::map<std::string, std::string> labels{};
  std::unordered_map<std::string, std::int64_t> quotas{};
  std::set<std::string> tags{};

  [[= schemacpp::validator]] schemacpp::Status check_invariants() const {
    if (max_retries > 0 && !steps.empty()) {
      return {};
    }
    return std::unexpected(
        schemacpp::rejection("workflow must have retries and steps"));
  }

  [[nodiscard]] bool operator==(const WorkflowConfig&) const = default;
};

struct McpContext {
  std::int64_t tenant_id{42};
  std::string request_id{"req_001"};
};

struct Tenant {
  std::int64_t id{};
};

[[nodiscard]] std::string encode_base64(const std::vector<std::byte>& bytes) {
  static constexpr std::string_view alphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((bytes.size() + 2U) / 3U) * 4U);
  for (std::size_t i = 0; i < bytes.size(); i += 3U) {
    const auto b0 = std::to_integer<std::uint32_t>(bytes[i]);
    const auto b1 =
        i + 1U < bytes.size() ? std::to_integer<std::uint32_t>(bytes[i + 1U]) : 0U;
    const auto b2 =
        i + 2U < bytes.size() ? std::to_integer<std::uint32_t>(bytes[i + 2U]) : 0U;
    const std::uint32_t triple = (b0 << 16U) | (b1 << 8U) | b2;
    out.push_back(alphabet[(triple >> 18U) & 0x3FU]);
    out.push_back(alphabet[(triple >> 12U) & 0x3FU]);
    out.push_back(i + 1U < bytes.size() ? alphabet[(triple >> 6U) & 0x3FU] : '=');
    out.push_back(i + 2U < bytes.size() ? alphabet[triple & 0x3FU] : '=');
  }
  return out;
}

[[nodiscard]] constexpr std::array<std::int8_t, 256> make_b64_table() noexcept {
  std::array<std::int8_t, 256> table{};
  table.fill(-1);
  for (int i = 'A'; i <= 'Z'; ++i) {
    table[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i - 'A');
  }
  for (int i = 'a'; i <= 'z'; ++i) {
    table[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i - 'a' + 26);
  }
  for (int i = '0'; i <= '9'; ++i) {
    table[static_cast<std::size_t>(i)] = static_cast<std::int8_t>(i - '0' + 52);
  }
  table[static_cast<std::size_t>('+')] = 62;
  table[static_cast<std::size_t>('/')] = 63;
  return table;
}

[[nodiscard]] schemacpp::Result<ByteBlob> decode_base64(const std::string_view text) {
  static constexpr auto table = make_b64_table();
  if (text.size() % 4U != 0U) {
    return std::unexpected(schemacpp::rejection("invalid base64 length"));
  }
  std::vector<std::byte> bytes{};
  bytes.reserve((text.size() / 4U) * 3U);
  for (std::size_t i = 0; i < text.size(); i += 4U) {
    const int v0 = table[static_cast<unsigned char>(text[i])];
    const int v1 = table[static_cast<unsigned char>(text[i + 1U])];
    const bool p2 = text[i + 2U] == '=';
    const bool p3 = text[i + 3U] == '=';
    const int v2 = p2 ? 0 : table[static_cast<unsigned char>(text[i + 2U])];
    const int v3 = p3 ? 0 : table[static_cast<unsigned char>(text[i + 3U])];
    if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) {
      return std::unexpected(schemacpp::rejection("invalid base64 character"));
    }
    const auto triple = (static_cast<std::uint32_t>(v0) << 18U) |
                        (static_cast<std::uint32_t>(v1) << 12U) |
                        (static_cast<std::uint32_t>(v2) << 6U) |
                        static_cast<std::uint32_t>(v3);
    bytes.push_back(static_cast<std::byte>((triple >> 16U) & 0xFFU));
    if (!p2) {
      bytes.push_back(static_cast<std::byte>((triple >> 8U) & 0xFFU));
    }
    if (!p3) {
      bytes.push_back(static_cast<std::byte>(triple & 0xFFU));
    }
  }
  return ByteBlob{std::move(bytes)};
}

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

[[nodiscard]] WorkflowConfig make_workflow() {
  WorkflowConfig cfg{
      .metadata = {.owner = "platform-team", .region = "us-west-2", .revision = 12},
      .workflow_name = "nightly-etl-pipeline",
      .description = "Synchronizes telemetry and validates snapshots",
      .max_retries = 5,
  };
  for (int i = 0; i < 8; ++i) {
    cfg.steps.emplace_back(HttpStep{
        .url = "https://api.example.internal/v1/jobs/" + std::to_string(i),
        .timeout_ms = 2000 + i * 500,
    });
    cfg.steps.emplace_back(ScriptStep{
        .command = "/usr/bin/validate_chunk",
        .args = {"--shard", std::to_string(i), "--strict"},
    });
  }
  for (int i = 0; i < 12; ++i) {
    cfg.labels.emplace("label_" + std::to_string(i), "value_" + std::to_string(i));
    cfg.quotas.emplace("quota_" + std::to_string(i), 1000LL + i * 100LL);
    cfg.tags.emplace("tag_" + std::to_string(i));
  }
  return cfg;
}

} // namespace bench

template <> struct schemacpp::adapter<bench::ByteBlob> {
  using wire_type = std::string;
  static schemacpp::Result<bench::ByteBlob> from_wire(std::string wire) {
    return bench::decode_base64(wire);
  }
  static schemacpp::Result<std::string> to_wire(const bench::ByteBlob& value) {
    return bench::encode_base64(value.data());
  }
};

template <> struct schemacpp::supplier<bench::Tenant, bench::McpContext> {
  static bench::Tenant supply(const bench::McpContext& ctx) {
    return bench::Tenant{.id = ctx.tenant_id};
  }
};

namespace bench_tools {

[[= schemacpp::tool{"Add two integers"}]] inline std::int64_t add(std::int64_t left,
                                                                  std::int64_t right) {
  return left + right;
}

[[= schemacpp::tool{"Reverse a route"}]] inline bench::Route
    reverse(bench::Route route) {
  return bench::Route{.points = {route.points.rbegin(), route.points.rend()},
                      .name = route.name};
}

} // namespace bench_tools

namespace mcp_catalog {

[[= schemacpp::tool{"Read a file slice"}]] inline std::string
    read_file(std::string path, std::int32_t offset = 0, std::int32_t limit = 200) {
  return path + ":" + std::to_string(offset) + "+" + std::to_string(limit);
}

[[= schemacpp::tool{"Write a file"}]] inline std::int64_t
    write_file(std::string path, std::string content) {
  return static_cast<std::int64_t>(path.size() + content.size());
}

[[= schemacpp::tool{"Search text"}]] inline std::int32_t
    grep_search(std::string query, std::string root = ".", bool case_sensitive = true) {
  return static_cast<std::int32_t>(query.size() + root.size() +
                                   (case_sensitive ? 1U : 0U));
}

[[= schemacpp::tool{"List directory"}]] inline std::int32_t list_dir(std::string path) {
  return static_cast<std::int32_t>(path.size());
}

[[= schemacpp::tool{"Get weather"}]] inline std::string
    get_weather(std::string city,
                [[= schemacpp::range{.min = 1, .max = 14}]] std::int32_t days = 3) {
  return city + ":" + std::to_string(days);
}

[[= schemacpp::tool{"Ping host"}]] inline bool ping_host(std::string host) {
  return !host.empty();
}

[[= schemacpp::tool{"Compute sum"}]] inline std::int64_t sum_pair(std::int64_t a,
                                                                  std::int64_t b) {
  return a + b;
}

[[= schemacpp::tool{"Multiply pair"}]] inline std::int64_t mul_pair(std::int64_t a,
                                                                    std::int64_t b) {
  return a * b;
}

[[= schemacpp::tool{"Tenant scoped lookup"}]] inline std::int64_t
    tenant_lookup(bench::Tenant tenant, std::string key) {
  return tenant.id + static_cast<std::int64_t>(key.size());
}

[[= schemacpp::tool{"Echo message"}]] inline std::string echo_msg(std::string text) {
  return text;
}

[[= schemacpp::tool{"Count route points"}]] inline std::int64_t
    count_route(bench::Route route) {
  return static_cast<std::int64_t>(route.points.size());
}

[[= schemacpp::tool{"Format tag"}]] inline std::string format_tag(std::string prefix,
                                                                  std::int64_t seq) {
  return prefix + "_" + std::to_string(seq);
}

[[= schemacpp::tool{"Check quota"}]] inline bool check_quota(bench::Tenant tenant,
                                                             std::int64_t requested) {
  return requested <= tenant.id * 100;
}

[[= schemacpp::tool{"Delete key"}]] inline bool delete_key(std::string key) {
  return !key.empty();
}

[[= schemacpp::tool{"Status code"}]] inline std::int32_t status_code(std::string name) {
  return static_cast<std::int32_t>(name.size());
}

[[= schemacpp::tool{"Version info"}]] inline std::string version_info() {
  return "1.0.0";
}

} // namespace mcp_catalog

namespace {

// 100 messages of three blocks each: about 33 KB of canonical JSON.
constexpr std::size_t message_count = 100;

[[nodiscard]] const schemacpp::Json& conversation_text() {
  static const auto text =
      schemacpp::encode(bench::make_conversation(message_count)).value();
  return text;
}

[[nodiscard]] const schemacpp::Json& large_conversation_text() {
  static const auto text = schemacpp::encode(bench::make_conversation(1000)).value();
  return text;
}

// Appends the value `view` shows with each object's members in reverse key
// order and a space after every ':' and ','.
void append_unordered(std::string& text, const schemacpp::JsonView& view) {
  switch (view.kind()) {
  case schemacpp::JsonKind::object:
    text += '{';
    for (std::size_t index = view.size(); index > 0; --index) {
      const auto key = *view.key_at(index - 1);
      text += schemacpp::escape_json_string(key) + ": ";
      append_unordered(text, *view.find(key));
      text += index > 1 ? ", " : "";
    }
    text += '}';
    break;
  case schemacpp::JsonKind::array:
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

[[nodiscard]] schemacpp::Json make_unordered(const schemacpp::Json& canonical) {
  schemacpp::Json unordered{};
  append_unordered(unordered.text, schemacpp::JsonView::parse(canonical).value());
  return unordered;
}

// The conversation as a writer that neither sorts keys nor omits whitespace
// spells it.
[[nodiscard]] const schemacpp::Json& unordered_conversation_text() {
  static const schemacpp::Json text = make_unordered(conversation_text());
  return text;
}

void measure(const std::string& name, auto operation, auto check,
             const std::size_t payload_bytes = 0) {
  CAPTURE(name);
  REQUIRE(check(operation()));
  bench_metrics::SectionReport::record(
      bench_metrics::profile_operation(name, operation, payload_bytes));
  BENCHMARK(std::string{name}) { return operation(); };
}

struct Plain {
  double x;
};

struct Constrained {
  [[= schemacpp::range{.min = 0, .max = 100}]] double x;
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
  const auto view = schemacpp::JsonView::parse(text).value();
  const schemacpp::DecodeOptions options{.coerce_scalars = quoted};
  const auto check = [](const auto& rows) {
    return rows && rows->size() == number_count &&
           std::ranges::all_of(*rows, [](const Row& row) { return row.x == 2.75; });
  };
  measure(
      name + ", text",
      [&] { return schemacpp::decode<std::vector<Row>>(text, options); }, check,
      text.size());
  measure(
      name + ", view",
      [&] { return schemacpp::decode<std::vector<Row>>(view, options); }, check,
      text.size());
}

struct Record {
  std::string text;
};

struct Checked {
  std::string text;
  [[= schemacpp::range{.min = 0}]] int revision;
};

void replacement(const std::string& name, const std::size_t size) {
  schemacpp::patch_t<Record> patch{};
  patch.text = std::string(size, 'x');
  measure(
      name,
      [&] {
        Record empty{};
        schemacpp::apply_patch(empty, patch).value();
        return empty;
      },
      [&](const auto& value) { return value.text == *patch.text; }, size);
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

[[nodiscard]] std::string make_escaped_string(const std::size_t target_bytes) {
  std::string raw;
  raw.reserve(target_bytes + 64U);
  while (raw.size() < target_bytes) {
    raw += "line with \"quotes\", \\slashes\\, tabs\t, newlines\n, and café 🚀. ";
  }
  return raw;
}

[[nodiscard]] std::vector<std::byte> make_binary_bytes(const std::size_t size) {
  std::vector<std::byte> bytes(size);
  for (std::size_t i = 0; i < size; ++i) {
    bytes[i] = static_cast<std::byte>((i * 131U + 17U) & 0xFFU);
  }
  return bytes;
}

} // namespace

TEST_CASE("JSON core", "[json]") {
  bench_metrics::SectionReport report{"JSON core"};
  const auto& text = conversation_text();
  const auto& unordered = unordered_conversation_text();
  const auto check = [&](const auto& view) {
    return view && view->to_json().text == text.text;
  };
  measure(
      "JsonView::parse", [&] { return schemacpp::JsonView::parse(text); }, check,
      text.text.size());
  measure(
      "is_valid_json", [&] { return schemacpp::is_valid_json(text.text); },
      [](bool valid) { return valid; }, text.text.size());
  measure(
      "JsonView::parse and to_json",
      [&] { return schemacpp::JsonView::parse(text).value().to_json(); },
      [&](const auto& json) { return json.text == text.text; }, text.text.size());
  measure(
      "JsonView::parse, keys out of order",
      [&] { return schemacpp::JsonView::parse(unordered); }, check,
      unordered.text.size());
}

TEST_CASE("JSON sizes and utilities", "[json][sizes]") {
  bench_metrics::SectionReport report{"JSON sizes and utilities"};
  const std::string tiny =
      R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"read_file","arguments":{"path":"src/main.cpp","offset":120,"limit":80}}})";
  measure(
      "JsonView::parse (tiny 137B)", [&] { return schemacpp::JsonView::parse(tiny); },
      [](const auto& view) { return view.has_value(); }, tiny.size());
  measure(
      "is_valid_json (tiny 137B)", [&] { return schemacpp::is_valid_json(tiny); },
      [](bool valid) { return valid; }, tiny.size());

  const auto& large = large_conversation_text();
  const auto large_unordered = make_unordered(large);
  const auto large_view = schemacpp::JsonView::parse(large).value();
  measure(
      "JsonView::parse (large 330KB)",
      [&] { return schemacpp::JsonView::parse(large); },
      [](const auto& view) { return view.has_value(); }, large.text.size());
  measure(
      "JsonView::parse unordered (large 330KB)",
      [&] { return schemacpp::JsonView::parse(large_unordered); },
      [](const auto& view) { return view.has_value(); }, large_unordered.text.size());
  measure(
      "is_valid_json (large 330KB)",
      [&] { return schemacpp::is_valid_json(large.text); },
      [](bool valid) { return valid; }, large.text.size());
  measure(
      "JsonView::to_json (large 330KB)", [&] { return large_view.to_json(); },
      [&](const auto& json) { return json.text.size() == large.text.size(); },
      large.text.size());

  const auto raw_escaped = make_escaped_string(64UZ * 1024U);
  const auto json_escaped = schemacpp::escape_json_string(raw_escaped);
  measure(
      "JsonView::parse (escaped 64KB string)",
      [&] { return schemacpp::JsonView::parse(json_escaped); },
      [&](const auto& view) { return view && view->string() == raw_escaped; },
      json_escaped.size());
  measure(
      "escape_json_string (64KB)",
      [&] { return schemacpp::escape_json_string(raw_escaped); },
      [&](const auto& out) { return out == json_escaped; }, raw_escaped.size());
  measure(
      "is_valid_utf8 (64KB)", [&] { return schemacpp::is_valid_utf8(raw_escaped); },
      [](bool valid) { return valid; }, raw_escaped.size());

  const auto& conv = conversation_text();
  const auto& unordered = unordered_conversation_text();
  const auto conv_view = schemacpp::JsonView::parse(conv).value();
  measure(
      "compact_json (unordered 33KB)",
      [&] { return schemacpp::compact_json(unordered.text); },
      [](const auto& out) { return out.has_value(); }, unordered.text.size());
  measure(
      "to_pretty_json (33KB)", [&] { return conv_view.to_pretty_json(2); },
      [](const auto& json) { return !json.text.empty(); }, conv.text.size());
  measure(
      "JsonView::at_pointer (deep)",
      [&] { return conv_view.at_pointer("/messages/50/content/1/name"); },
      [](const auto& node) { return node && node->string() == "forecast"; });
}

TEST_CASE("reflected codec", "[codec]") {
  bench_metrics::SectionReport report{"reflected codec"};
  const auto conversation = bench::make_conversation(message_count);
  const auto& text = conversation_text();
  const auto view = schemacpp::JsonView::parse(text).value();
  const auto& unordered = unordered_conversation_text();
  const auto encoded = [&](const auto& json) {
    return json && json->text == text.text;
  };
  const auto decoded = [&](const auto& value) {
    return value && value->messages.size() == message_count &&
           encoded(schemacpp::encode(*value));
  };
  measure(
      "encode (canonical)", [&] { return schemacpp::encode(conversation); }, encoded,
      text.text.size());
  measure(
      "encode_verbatim", [&] { return schemacpp::encode_verbatim(conversation); },
      encoded, text.text.size());
  std::string buffer{};
  buffer.reserve(text.text.size());
  const auto appended = [&](const auto& status) {
    return status && buffer == text.text;
  };
  measure(
      "encode_into",
      [&] {
        buffer.clear();
        return schemacpp::encode_into(conversation, buffer);
      },
      appended, text.text.size());
  measure(
      "encode_verbatim_into",
      [&] {
        buffer.clear();
        return schemacpp::encode_verbatim_into(conversation, buffer);
      },
      appended, text.text.size());
  measure(
      "decode from text", [&] { return schemacpp::decode<bench::Conversation>(text); },
      decoded, text.text.size());
  measure(
      "decode from a parsed view",
      [&] { return schemacpp::decode<bench::Conversation>(view); }, decoded,
      text.text.size());
  measure(
      "decode from text, keys out of order",
      [&] { return schemacpp::decode<bench::Conversation>(unordered); }, decoded,
      unordered.text.size());
}

TEST_CASE("bound tool calls", "[tools]") {
  bench_metrics::SectionReport report{"bound tool calls"};
  const auto tools = schemacpp::bind<^^bench_tools>();
  REQUIRE(tools.size() == 2);
  const auto& add = tools[0].invoke;
  const auto& reverse = tools[1].invoke;
  const schemacpp::Json simple{.text = R"({"left":40,"right":2})"};
  const schemacpp::Json route{
      .text =
          R"({"name":"loop","points":[{"x":1,"y":2},{"x":3,"y":4},{"x":5,"y":6}]})"};
  const auto sum = [](const auto& json) { return json && json->text == "42"; };
  const auto reversed = [](const auto& json) {
    return json &&
           json->text ==
               R"({"name":"loop","points":[{"x":5,"y":6},{"x":3,"y":4},{"x":1,"y":2}]})";
  };
  measure(
      "synthesized arguments", [&] { return add(simple.text); }, sum,
      simple.text.size());
  measure(
      "aggregate arguments and result", [&] { return reverse(route.text); }, reversed,
      route.text.size());

  // The host already has the arguments as part of a larger document.
  const auto message = schemacpp::JsonView::parse(
                           R"({"calls":[{"name":"add","arguments":)" + simple.text +
                           R"(},{"name":"reverse","arguments":)" + route.text + "}]}")
                           .value();
  const auto calls = message.find("calls").value();
  const auto add_arguments = calls.at(0).value().find("arguments").value();
  const auto reverse_arguments = calls.at(1).value().find("arguments").value();
  measure(
      "synthesized, from a view", [&] { return add(add_arguments); }, sum,
      simple.text.size());
  measure(
      "synthesized, view written out", [&] { return add(add_arguments.to_json()); },
      sum, simple.text.size());
  measure(
      "aggregate, from a view", [&] { return reverse(reverse_arguments); }, reversed,
      route.text.size());
  measure(
      "aggregate, view written out",
      [&] { return reverse(reverse_arguments.to_json()); }, reversed,
      route.text.size());
}

TEST_CASE("MCP tool dispatch and setup", "[tools][mcp]") {
  bench_metrics::SectionReport report{"MCP tool dispatch and setup"};
  const auto tool_set = schemacpp::ToolSet<bench::McpContext>::make(
                            schemacpp::bind<^^mcp_catalog, bench::McpContext>())
                            .value();
  REQUIRE(tool_set.tools().size() == 16);
  const bench::McpContext ctx{.tenant_id = 42, .request_id = "req_99"};
  const std::string sum_args = R"({"a":40,"b":2})";
  const auto sum_view = schemacpp::JsonView::parse(sum_args).value();
  const std::string read_default_args = R"({"path":"src/main.cpp"})";
  const std::string tenant_args = R"({"key":"session_token"})";

  measure(
      "ToolSet::invoke (tiny text, 16 tools)",
      [&] { return tool_set.invoke("sum_pair", ctx, sum_args); },
      [](const auto& res) { return res && res->text == "42"; }, sum_args.size());
  measure(
      "ToolSet::invoke (tiny view, 16 tools)",
      [&] { return tool_set.invoke("sum_pair", ctx, sum_view); },
      [](const auto& res) { return res && res->text == "42"; }, sum_args.size());
  measure(
      "ToolSet::invoke (defaulted args, text)",
      [&] { return tool_set.invoke("read_file", ctx, read_default_args); },
      [](const auto& res) { return res && res->text == R"("src/main.cpp:0+200")"; },
      read_default_args.size());
  measure(
      "ToolSet::invoke (supplier ctx, text)",
      [&] { return tool_set.invoke("tenant_lookup", ctx, tenant_args); },
      [](const auto& res) { return res && res->text == "55"; }, tenant_args.size());
  measure(
      "ToolSet::invoke (unknown tool error)",
      [&] { return tool_set.invoke("nonexistent_tool", ctx, sum_args); },
      [](const auto& res) { return !res; }, sum_args.size());
  measure(
      "bind + ToolSet::make (16 tools)",
      [&] {
        return schemacpp::ToolSet<bench::McpContext>::make(
            schemacpp::bind<^^mcp_catalog, bench::McpContext>());
      },
      [](const auto& res) { return res && res->tools().size() == 16; });
}

TEST_CASE("binary and dense payloads", "[codec][binary]") {
  bench_metrics::SectionReport report{"binary and dense payloads"};
  const auto raw_bytes = make_binary_bytes(64UZ * 1024U);
  const bench::BinaryArtifact adapted{
      .content_type = "application/octet-stream",
      .id = "blob_001",
      .payload = bench::ByteBlob{raw_bytes},
  };
  const bench::Base64Artifact plain{
      .content_type = "application/octet-stream",
      .id = "blob_001",
      .payload = bench::encode_base64(raw_bytes),
  };
  const auto blob_json = schemacpp::encode(plain).value();
  measure(
      "encode base64 string (88KB)", [&] { return schemacpp::encode(plain); },
      [&](const auto& json) { return json && json->text == blob_json.text; },
      blob_json.text.size());
  measure(
      "decode base64 string, text (88KB)",
      [&] { return schemacpp::decode<bench::Base64Artifact>(blob_json); },
      [&](const auto& val) {
        return val && val->payload.size() == plain.payload.size();
      },
      blob_json.text.size());
  measure(
      "encode adapted ByteBlob (64KB->88KB)",
      [&] { return schemacpp::encode(adapted); },
      [&](const auto& json) { return json && json->text == blob_json.text; },
      blob_json.text.size());
  measure(
      "decode adapted ByteBlob, text (88KB)",
      [&] { return schemacpp::decode<bench::BinaryArtifact>(blob_json); },
      [&](const auto& val) { return val && val->payload == adapted.payload; },
      blob_json.text.size());

  std::vector<std::int64_t> ints(4096);
  std::vector<double> floats(4096);
  for (std::size_t i = 0; i < ints.size(); ++i) {
    ints[i] = static_cast<std::int64_t>(i) * 7919LL - 10000000LL;
    floats[i] = static_cast<double>(i) * 0.125 + 0.00390625;
  }
  const auto ints_json = schemacpp::encode(ints).value();
  const auto floats_json = schemacpp::encode(floats).value();
  measure(
      "encode 4096 int64 array", [&] { return schemacpp::encode(ints); },
      [&](const auto& json) { return json && json->text == ints_json.text; },
      ints_json.text.size());
  measure(
      "decode 4096 int64 array, text",
      [&] { return schemacpp::decode<std::vector<std::int64_t>>(ints_json); },
      [](const auto& val) { return val && val->size() == 4096; },
      ints_json.text.size());
  measure(
      "encode 4096 double array (canonical)", [&] { return schemacpp::encode(floats); },
      [&](const auto& json) { return json && json->text == floats_json.text; },
      floats_json.text.size());
  measure(
      "encode 4096 double array (verbatim)",
      [&] { return schemacpp::encode_verbatim(floats); },
      [](const auto& json) { return json.has_value(); }, floats_json.text.size());
  measure(
      "decode 4096 double array, text",
      [&] { return schemacpp::decode<std::vector<double>>(floats_json); },
      [](const auto& val) { return val && val->size() == 4096; },
      floats_json.text.size());
}

TEST_CASE("nested reflected models", "[codec][nested]") {
  bench_metrics::SectionReport report{"nested reflected models"};
  const auto workflow = bench::make_workflow();
  auto invalid_workflow = workflow;
  invalid_workflow.max_retries = 500;
  invalid_workflow.metadata.region.clear();
  const auto text = schemacpp::encode(workflow).value();
  const auto view = schemacpp::JsonView::parse(text).value();

  measure(
      "nested model encode", [&] { return schemacpp::encode(workflow); },
      [&](const auto& json) { return json && json->text == text.text; },
      text.text.size());
  measure(
      "nested model encode_checked",
      [&] { return schemacpp::encode_checked(workflow); },
      [&](const auto& json) { return json && json->text == text.text; },
      text.text.size());
  measure(
      "nested model decode, text",
      [&] { return schemacpp::decode<bench::WorkflowConfig>(text); },
      [&](const auto& val) { return val && *val == workflow; }, text.text.size());
  measure(
      "nested model decode, view",
      [&] { return schemacpp::decode<bench::WorkflowConfig>(view); },
      [&](const auto& val) { return val && *val == workflow; }, text.text.size());
  measure(
      "nested model validate (valid)", [&] { return schemacpp::validate(workflow); },
      [](const auto& status) { return status.has_value(); }, text.text.size());
  measure(
      "nested model validate (invalid)",
      [&] { return schemacpp::validate(invalid_workflow); },
      [](const auto& status) { return !status; }, text.text.size());
}

TEST_CASE("scalar controls and failures", "[codec][numbers]") {
  bench_metrics::SectionReport report{"scalar controls and failures"};
  numbers<Plain>("native plain", false);
  numbers<Plain>("quoted plain", true);
  numbers<Constrained>("native constrained", false);
  numbers<Constrained>("quoted constrained", true);

  const auto bad = repeated_array(R"({"x":null})");
  const auto view = schemacpp::JsonView::parse(bad).value();
  const auto capped = [](const auto& result) {
    return !result && result.error().issues.size() == schemacpp::max_issues &&
           result.error().issues.back().kind == schemacpp::IssueKind::wrong_type;
  };
  measure(
      "issue cap, text",
      [&] { return schemacpp::decode<std::vector<Constrained>>(bad); }, capped,
      bad.size());
  measure(
      "issue cap, view",
      [&] { return schemacpp::decode<std::vector<Constrained>>(view); }, capped,
      bad.size());
}

TEST_CASE("patch replacements", "[codec][patch]") {
  bench_metrics::SectionReport report{"patch replacements"};
  constexpr auto large = 256UZ * 1024;
  replacement("small replacement", 8);
  replacement("large replacement", large);

  // Alternate two revisions so that every timed edit changes the value. An
  // unchanged-value shortcut cannot skew it.
  Checked value{std::string(large, 'x'), 0};
  std::array<schemacpp::patch_t<Checked>, 2> patches{};
  patches[0].revision = 1;
  patches[1].revision = 2;
  for (const auto& patch : patches) {
    REQUIRE(schemacpp::apply_patch(value, patch));
    REQUIRE(value.revision == *patch.revision);
  }
  std::size_t next = 0;
  measure(
      "scalar edit, large checked model",
      [&] {
        const auto& patch = patches[next];
        next ^= 1U;
        return schemacpp::apply_patch(value, patch);
      },
      [&](const auto& status) {
        return status && value.revision == 1 && value.text.size() == large;
      },
      large);
}

TEST_CASE("schema and patch workflows", "[codec][patch][schema]") {
  bench_metrics::SectionReport report{"schema and patch workflows"};
  constexpr auto std_schema = schemacpp::schema_v<bench::WorkflowConfig>;
  constexpr auto cmp_schema =
      schemacpp::schema_v<bench::WorkflowConfig, schemacpp::SchemaMode::compact>;
  measure(
      "JsonView::parse(schema_v standard)",
      [&] { return schemacpp::JsonView::parse(std_schema); },
      [](const auto& view) { return view.has_value(); }, std_schema.size());
  measure(
      "JsonView::parse(schema_v compact)",
      [&] { return schemacpp::JsonView::parse(cmp_schema); },
      [](const auto& view) { return view.has_value(); }, cmp_schema.size());

  const auto wf_before = bench::make_workflow();
  auto wf_after = wf_before;
  wf_after.max_retries = 9;
  wf_after.metadata.revision = 13;
  measure(
      "diff (unchanged workflow)",
      [&] { return schemacpp::diff(wf_before, wf_before); },
      [](const auto& patch) { return !patch.max_retries.has_value(); });
  measure(
      "diff (2 fields changed workflow)",
      [&] { return schemacpp::diff(wf_before, wf_after); },
      [](const auto& patch) { return patch.max_retries == 9; });

  const auto patch_a = schemacpp::encode(schemacpp::diff(wf_before, wf_after)).value();
  auto wf_alt = wf_after;
  wf_alt.max_retries = 5;
  wf_alt.metadata.revision = 12;
  const auto patch_b = schemacpp::encode(schemacpp::diff(wf_after, wf_alt)).value();
  auto wf_live = wf_before;
  std::size_t wf_turn = 0;
  measure(
      "decode patch + apply_patch (workflow)",
      [&] {
        const auto& src = (wf_turn++ & 1U) == 0U ? patch_a : patch_b;
        auto patch =
            schemacpp::decode<schemacpp::patch_t<bench::WorkflowConfig>>(src).value();
        return schemacpp::apply_patch(wf_live, std::move(patch));
      },
      [](const auto& status) { return status.has_value(); }, patch_a.text.size());

  constexpr auto large = 256UZ * 1024U;
  Checked checked_model{std::string(large, 'x'), 0};
  int move_rev = 1;
  measure(
      "apply_patch move (large checked scalar)",
      [&] {
        schemacpp::patch_t<Checked> patch{};
        patch.revision = move_rev;
        move_rev ^= 3;
        return schemacpp::apply_patch(checked_model, std::move(patch));
      },
      [&](const auto& status) {
        return status && checked_model.revision == 1 &&
               checked_model.text.size() == large;
      },
      large);
}

TEST_CASE("malformed and error paths", "[json][codec][errors]") {
  bench_metrics::SectionReport report{"malformed and error paths"};
  const std::string early_bad = R"({"key": [1, 2, tru]})";
  auto late_bad = conversation_text().text;
  late_bad[late_bad.size() - 3U] = '!';
  std::string bad_utf8(64UZ * 1024U, 'a');
  bad_utf8.front() = '"';
  bad_utf8.back() = '"';
  bad_utf8[bad_utf8.size() - 4U] = static_cast<char>(0xFFU);

  std::string dup_keys = R"({"a":1,"b":2,"c":3,"a":4})";
  const schemacpp::JsonParseOptions reject_dup{.reject_duplicate_keys = true};

  measure(
      "parse invalid JSON (early)",
      [&] { return schemacpp::JsonView::parse(early_bad); },
      [](const auto& res) { return !res; }, early_bad.size());
  measure(
      "parse invalid JSON (late 33KB)",
      [&] { return schemacpp::JsonView::parse(late_bad); },
      [](const auto& res) { return !res; }, late_bad.size());
  measure(
      "parse invalid UTF-8 (64KB)",
      [&] { return schemacpp::JsonView::parse(bad_utf8); },
      [](const auto& res) { return !res; }, bad_utf8.size());
  measure(
      "parse duplicate keys rejected",
      [&] { return schemacpp::JsonView::parse(dup_keys, reject_dup); },
      [](const auto& res) { return !res; }, dup_keys.size());

  const std::string unknown_member = R"({"name":"loop","points":[],"unexpected":123})";
  const std::string missing_fields = R"({})";
  const std::string bad_constraints = R"({"x":999})";
  measure(
      "decode unknown member error",
      [&] { return schemacpp::decode<bench::Route>(unknown_member); },
      [](const auto& res) { return !res; }, unknown_member.size());
  const schemacpp::DecodeOptions require_all{.require_all_members = true};
  measure(
      "decode missing required fields error",
      [&] { return schemacpp::decode<bench::Route>(missing_fields, require_all); },
      [](const auto& res) { return !res; }, missing_fields.size());
  measure(
      "decode constraint violation error",
      [&] { return schemacpp::decode<Constrained>(bad_constraints); },
      [](const auto& res) { return !res; }, bad_constraints.size());
}

TEST_CASE("enum lookup", "[codec][enum]") {
  bench_metrics::SectionReport report{"enum lookup"};
  const auto text = repeated_array(R"("c63")");
  const auto view = schemacpp::JsonView::parse(text).value();
  measure(
      "enum 64, last name, view",
      [&] { return schemacpp::decode<std::vector<Code>>(view); },
      [](const auto& values) {
        return values && values->size() == number_count &&
               std::ranges::all_of(*values,
                                   [](Code code) { return code == Code::c63; });
      },
      text.size());
}

TEST_CASE("wide object", "[codec][wide]") {
  bench_metrics::SectionReport report{"wide object"};
  std::string text{"{"};
  for (int index = 0; index < 64; ++index) {
    if (index != 0) {
      text += ',';
    }
    text += std::format(R"("f{:02}":{})", index, index);
  }
  text += '}';
  const auto view = schemacpp::JsonView::parse(text).value();
  const auto row = schemacpp::decode<Wide>(view).value();
  const auto encoded = [&](const auto& json) { return json && json->text == text; };
  const auto decoded = [&](const auto& value) {
    return value && encoded(schemacpp::encode(*value));
  };
  measure("wide encode", [&] { return schemacpp::encode(row); }, encoded, text.size());
  measure(
      "wide decode, text", [&] { return schemacpp::decode<Wide>(text); }, decoded,
      text.size());
  measure(
      "wide decode, view", [&] { return schemacpp::decode<Wide>(view); }, decoded,
      text.size());
}
