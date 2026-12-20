// C++23 base64 encoder and strict RFC 4648 Section 4 decoder in <schemacpp/json.hpp>.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::vector<std::byte> bytes_of(const std::string_view text) {
  std::vector<std::byte> out{};
  out.reserve(text.size());
  for (const char ch : text) {
    out.push_back(static_cast<std::byte>(static_cast<unsigned char>(ch)));
  }
  return out;
}

consteval bool constexpr_round_trips() {
  // RFC 4648 Section 10 test vectors.
  if (!schemacpp::encode_base64({}).empty()) {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("f")) != "Zg==") {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("fo")) != "Zm8=") {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("foo")) != "Zm9v") {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("foob")) != "Zm9vYg==") {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("fooba")) != "Zm9vYmE=") {
    return false;
  }
  if (schemacpp::encode_base64(bytes_of("foobar")) != "Zm9vYmFy") {
    return false;
  }
  const auto empty = schemacpp::decode_base64("");
  if (!empty || !empty->empty()) {
    return false;
  }
  const auto foobar = schemacpp::decode_base64("Zm9vYmFy");
  if (!foobar || *foobar != bytes_of("foobar")) {
    return false;
  }
  return !schemacpp::decode_base64("Zg").has_value() &&
         !schemacpp::decode_base64("AB==").has_value();
}

static_assert(constexpr_round_trips());

} // namespace

TEST_CASE(
    "encode_base64 and decode_base64 match RFC 4648 vectors and all byte values") {
  CHECK(schemacpp::encode_base64({}).empty());
  CHECK(schemacpp::decode_base64("") == std::vector<std::byte>{});

  // Round-trip every length 0..15 including embedded NULs and non-UTF-8 bytes.
  for (std::size_t length = 0; length <= 15; ++length) {
    std::vector<std::byte> raw{};
    raw.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
      raw.push_back(static_cast<std::byte>(i == 0 ? 0x00U : (0xFFU - i)));
    }
    const std::string encoded = schemacpp::encode_base64(raw);
    CHECK(encoded.size() % 4U == 0U);
    const auto decoded = schemacpp::decode_base64(encoded);
    REQUIRE(decoded);
    CHECK(*decoded == raw);
  }

  // Every byte value 0x00..0xFF round-trips cleanly.
  std::array<std::byte, 256> all_bytes{};
  for (std::size_t i = 0; i < all_bytes.size(); ++i) {
    all_bytes[i] = static_cast<std::byte>(i);
  }
  const std::string encoded = schemacpp::encode_base64(all_bytes);
  const auto decoded = schemacpp::decode_base64(encoded);
  REQUIRE(decoded);
  CHECK(decoded->size() == 256U);
  for (std::size_t i = 0; i < all_bytes.size(); ++i) {
    CHECK((*decoded)[i] == all_bytes[i]);
  }
}

TEST_CASE("decode_base64 rejects invalid characters, lengths, padding, and trailing "
          "bits") {
  for (const std::string_view invalid : {
           "A",          // length % 4 == 1
           "Zg",         // unpadded (length % 4 == 2)
           "Zm8",        // unpadded (length % 4 == 3)
           "Zm9vA",      // length % 4 == 1 after full block
           "Zm9v!",      // non-alphabet ASCII
           "Zm 9v",      // whitespace inside
           "Zm9v\n",     // trailing newline
           "Zm9-",       // URL-safe '-'
           "Zm9_",       // URL-safe '_'
           "====",       // all padding
           "A===",       // excess padding
           "AB=A",       // misplaced padding at index 2
           "A=AA",       // misplaced padding at index 1
           "=AAA",       // misplaced padding at index 0
           "AA==AAAA",   // padding before final quantum
           "AAA=AAAA",   // single padding before final quantum
           "AB==",       // non-zero 4 trailing pad bits
           "AAB=",       // non-zero 2 trailing pad bits
           "\xC3\xA9==", // non-ASCII bytes
       }) {
    CAPTURE(invalid);
    CHECK_FALSE(schemacpp::decode_base64(invalid).has_value());
  }

  // Embedded NUL inside base64 text is rejected too.
  CHECK_FALSE(schemacpp::decode_base64(std::string_view{"AA\0A", 4}).has_value());
}
