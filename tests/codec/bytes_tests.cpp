// std::vector<std::byte> (and encode-only std::span<const std::byte>) encode as
// standard RFC 4648 padded base64 strings with JSON Schema contentEncoding: "base64".

#include "mentions.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <map>
#include <optional>
#include <schemacpp/annotations.hpp>
#include <schemacpp/codec.hpp>
#include <schemacpp/diagnostics.hpp>
#include <schemacpp/json.hpp>
#include <schemacpp/tools.hpp>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace bytes_tests {

using Bytes = std::vector<std::byte>;

inline schemacpp::Status max_four_bytes(const Bytes& value) {
  return value.size() <= 4U ? schemacpp::Status{}
                            : schemacpp::fail("must be at most 4 bytes");
}

struct ImageContent {
  [[= schemacpp::description{"Raw PNG bytes"}]]
      [[= schemacpp::keyword_string{"contentMediaType", "image/png"}]] Bytes data;

  [[= schemacpp::skip_null]] std::optional<Bytes> thumbnail{};

  [[= schemacpp::check<&max_four_bytes>]] Bytes tag{std::byte{'H'}, std::byte{'i'}};

  [[= schemacpp::default_on_error]] Bytes fallback{};
};

struct Containers {
  std::vector<Bytes> chunks{};
  std::map<std::string, Bytes> blobs{};
  std::set<Bytes> unique_blobs{};
  std::tuple<Bytes, int> pair{};
};

struct BorrowedView {
  std::span<const std::byte> data;
};

struct[[= schemacpp::transparent]] Digest {
  Bytes value{};
};

// Concept checks.
static_assert(schemacpp::SupportedValue<Bytes>);
static_assert(schemacpp::Encodable<Bytes>);
static_assert(schemacpp::Decodable<Bytes>);
static_assert(schemacpp::Encodable<std::span<const std::byte>>);
static_assert(schemacpp::Encodable<std::span<std::byte>>);
static_assert(schemacpp::Encodable<BorrowedView>);
static_assert(!schemacpp::SupportedValue<std::span<const std::byte>>);
static_assert(!schemacpp::Decodable<std::span<const std::byte>>);
static_assert(!schemacpp::SupportedValue<std::byte>);
static_assert(mentions(schemacpp::supported_value_diagnostic<std::byte>(),
                       "std::vector<std::byte>"));
static_assert(schemacpp::SupportedValue<ImageContent>);
static_assert(schemacpp::SupportedValue<Containers>);
static_assert(schemacpp::SupportedValue<Digest>);
static_assert(schemacpp::SupportedValue<std::variant<Bytes, int>>);

// Bytes and std::string share the JSON kind "string", so a variant rejects having both.
static_assert(!schemacpp::SupportedValue<std::variant<Bytes, std::string>>);
static_assert(
    mentions(schemacpp::supported_value_diagnostic<std::variant<Bytes, std::string>>(),
             "share the JSON kind string"));

// length, items, and pattern are rejected on std::vector<std::byte> with clear
// guidance.
struct BadLength {
  [[= schemacpp::length{.max = 8}]] Bytes data;
};
struct BadItems {
  [[= schemacpp::items{.max = 8}]] Bytes data;
};
struct BadPattern {
  [[= schemacpp::pattern{"^[A-Z]+$"}]] Bytes data;
};
static_assert(!schemacpp::SupportedValue<BadLength>);
static_assert(!schemacpp::SupportedValue<BadItems>);
static_assert(!schemacpp::SupportedValue<BadPattern>);
static_assert(mentions(schemacpp::supported_value_diagnostic<BadLength>(),
                       "schemacpp::check"));
static_assert(mentions(schemacpp::supported_value_diagnostic<BadItems>(),
                       "schemacpp::check"));

// contentEncoding is reserved on std::vector<std::byte>, still allowed on std::string.
struct ShadowEncoding {
  [[= schemacpp::keyword_string{"contentEncoding", "base64"}]] Bytes data;
};
struct StringEncoding {
  [[= schemacpp::keyword_string{"contentEncoding", "base64"}]] std::string text;
};
static_assert(!schemacpp::SupportedValue<ShadowEncoding>);
static_assert(mentions(schemacpp::supported_value_diagnostic<ShadowEncoding>(),
                       "cannot replace a generated keyword"));
static_assert(schemacpp::SupportedValue<StringEncoding>);

// Schema checks: schema_v, fields_v, defaults.
static_assert(schemacpp::schema_v<Bytes> ==
              R"({"contentEncoding":"base64","type":"string"})");
static_assert(
    schemacpp::schema_v<std::optional<Bytes>> ==
    R"({"anyOf":[{"contentEncoding":"base64","type":"string"},{"type":"null"}]})");
static_assert(
    schemacpp::schema_v<std::vector<Bytes>> ==
    R"({"items":{"contentEncoding":"base64","type":"string"},"type":"array"})");
static_assert(schemacpp::schema_v<std::map<std::string, Bytes>> ==
              R"({"additionalProperties":{"contentEncoding":"base64","type":"string"},)"
              R"("type":"object"})");
static_assert(schemacpp::schema_v<Digest> ==
              R"({"contentEncoding":"base64","type":"string"})");

static_assert(schemacpp::schema_v<ImageContent> ==
              R"({"additionalProperties":false,"properties":{)"
              R"("data":{"contentEncoding":"base64","contentMediaType":"image/png",)"
              R"("description":"Raw PNG bytes","type":"string"},)"
              R"("fallback":{"contentEncoding":"base64","default":"","type":"string"},)"
              R"("tag":{"contentEncoding":"base64","default":"SGk=","type":"string"},)"
              R"("thumbnail":{"anyOf":[{"contentEncoding":"base64","type":"string"},)"
              R"({"type":"null"}]}},)"
              R"("required":["data"],"type":"object"})");

static_assert(schemacpp::fields_v<ImageContent>[0].key == "data");
static_assert(schemacpp::fields_v<ImageContent>[0].schema ==
              R"({"contentEncoding":"base64","contentMediaType":"image/png",)"
              R"("description":"Raw PNG bytes","type":"string"})");

// Recursive template with Bytes gets portable $defs name.
template <typename Value> struct Tree {
  Value payload{};
  std::vector<Tree> children{};
};
static_assert(schemacpp::SupportedValue<Tree<Bytes>>);

namespace tool_ns {

[[= schemacpp::tool{"Echo binary payload"}]] Bytes
    echo_blob([[= schemacpp::description{"Binary input"}]][[= schemacpp::keyword_string{
                  "contentMediaType", "application/octet-stream"}]] Bytes blob,
              [[= schemacpp::skip_null]] std::optional<Bytes> extra) {
  if (extra) {
    blob.insert(blob.end(), extra->begin(), extra->end());
  }
  return blob;
}

} // namespace tool_ns

} // namespace bytes_tests

TEST_CASE("std::vector<std::byte> round-trips across all lengths modulo 3 and binary "
          "bytes") {
  using namespace bytes_tests;

  for (const Bytes& sample : {
           Bytes{},
           Bytes{std::byte{0x00}},
           Bytes{std::byte{0x00}, std::byte{0xFF}},
           Bytes{std::byte{0x80}, std::byte{0x00}, std::byte{0xFE}},
           Bytes{std::byte{0xFF}, std::byte{0x00}, std::byte{0x01}, std::byte{0x80}},
           Bytes{std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE}, std::byte{0xEF},
                 std::byte{0x00}},
       }) {
    const auto encoded = schemacpp::encode(sample);
    REQUIRE(encoded);
    const auto decoded = schemacpp::decode<Bytes>(*encoded);
    REQUIRE(decoded);
    CHECK(*decoded == sample);

    const auto borrowed = schemacpp::encode(BorrowedView{.data = sample});
    REQUIRE(borrowed);
    CHECK(borrowed->text == R"({"data":)" + encoded->text + "}");
  }

  // encode_into handles aliasing when a span views the destination buffer.
  std::string buffer{"Hi"};
  const auto status = schemacpp::encode_into(
      std::as_bytes(std::span{buffer.data(), buffer.size()}), buffer);
  CHECK(status);
  CHECK(buffer == R"(Hi"SGk=")");
}

TEST_CASE("std::vector<std::byte> reports decode issues with paths and honors "
          "constraints") {
  using namespace bytes_tests;

  const auto bad_type = schemacpp::decode<ImageContent>(R"({"data":123})");
  REQUIRE_FALSE(bad_type);
  REQUIRE(bad_type.error().issues.size() == 1);
  CHECK(bad_type.error().issues[0].kind == schemacpp::IssueKind::wrong_type);
  CHECK(schemacpp::json_path(bad_type.error().issues[0].path) == "$.data");
  CHECK(bad_type.error().issues[0].reason == "must be a base64 string");

  for (const std::string_view bad_b64 :
       {"Zg", "Zm8", "Zm9v!", "AB=A", "A===", "AB==", "AAB=", "AA==AAAA"}) {
    CAPTURE(bad_b64);
    const auto err = schemacpp::decode<ImageContent>(R"({"data":")" +
                                                     std::string{bad_b64} + R"("})");
    REQUIRE_FALSE(err);
    REQUIRE(err.error().issues.size() == 1);
    CHECK(err.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
    CHECK(schemacpp::json_path(err.error().issues[0].path) == "$.data");
    CHECK(err.error().issues[0].reason == "must be valid base64");
  }

  // default_on_error falls back on bad base64; skip_null optional omits/accepts null;
  // check<&max_four_bytes> validates decoded byte length.
  const auto ok = schemacpp::decode<ImageContent>(
      R"({"data":"AQID","fallback":"not-base64!","thumbnail":null})");
  REQUIRE(ok);
  CHECK(ok->data == Bytes{std::byte{1}, std::byte{2}, std::byte{3}});
  CHECK_FALSE(ok->thumbnail.has_value());
  CHECK(ok->tag == Bytes{std::byte{'H'}, std::byte{'i'}});
  CHECK(ok->fallback.empty());

  const auto too_long = schemacpp::decode<ImageContent>(
      R"({"data":"","tag":"AQIDBAU="})"); // 5 decoded bytes
  REQUIRE_FALSE(too_long);
  REQUIRE(too_long.error().issues.size() == 1);
  CHECK(too_long.error().issues[0].kind == schemacpp::IssueKind::failed_check);
  CHECK(schemacpp::json_path(too_long.error().issues[0].path) == "$.tag");
}

TEST_CASE("std::vector<std::byte> works in containers, variants, patches, and tools") {
  using namespace bytes_tests;

  const auto bad_containers = schemacpp::decode<Containers>(
      R"({"chunks":["AA==","bad"],"blobs":{"k":"AB=="},)"
      R"("unique_blobs":["AA==","AA=="],"pair":["Zg",1]})");
  REQUIRE_FALSE(bad_containers);
  REQUIRE(bad_containers.error().issues.size() == 4);
  CHECK(schemacpp::json_path(bad_containers.error().issues[0].path) == "$.chunks[1]");
  CHECK(schemacpp::json_path(bad_containers.error().issues[1].path) == "$.blobs.k");
  CHECK(schemacpp::json_path(bad_containers.error().issues[2].path) ==
        "$.unique_blobs[1]");
  CHECK(schemacpp::json_path(bad_containers.error().issues[3].path) == "$.pair[0]");

  using Choice = std::variant<Bytes, int>;
  const auto v_bytes = schemacpp::decode<Choice>(R"("SGk=")");
  REQUIRE(v_bytes);
  REQUIRE(std::holds_alternative<Bytes>(*v_bytes));
  CHECK(std::get<Bytes>(*v_bytes) == Bytes{std::byte{'H'}, std::byte{'i'}});

  // Patch diff and apply_patch.
  ImageContent original{.data = Bytes{std::byte{1}}};
  ImageContent edited = original;
  edited.data = Bytes{std::byte{2}, std::byte{3}};
  const auto patch = schemacpp::diff(original, edited);
  REQUIRE(patch.data.has_value());
  CHECK(schemacpp::apply_patch(original, patch));
  CHECK(original.data == edited.data);

  // Bound tool parameters and result.
  auto tools = schemacpp::bind<^^tool_ns>();
  REQUIRE(tools.size() == 1);
  CHECK(tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("blob":{"contentEncoding":"base64",)"
        R"("contentMediaType":"application/octet-stream",)"
        R"("description":"Binary input","type":"string"},)"
        R"("extra":{"anyOf":[{"contentEncoding":"base64","type":"string"},)"
        R"({"type":"null"}]}},)"
        R"("required":["blob"],"type":"object"})");
  REQUIRE(tools[0].output_schema.has_value());
  CHECK(tools[0].output_schema->text ==
        R"({"contentEncoding":"base64","type":"string"})");

  const auto replied = tools[0].invoke(R"({"blob":"SGk=","extra":"IQ=="})");
  REQUIRE(replied);
  CHECK(replied->text == R"("SGkh")");

  const auto bad_call = tools[0].invoke(R"({"blob":"not-valid"})");
  REQUIRE_FALSE(bad_call);
  REQUIRE(bad_call.error().issues.size() == 1);
  CHECK(schemacpp::json_path(bad_call.error().issues[0].path) == "$.blob");
  CHECK(bad_call.error().issues[0].kind == schemacpp::IssueKind::violated_constraint);
}
