#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <new>
#include <optional>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

// Strict RFC 8259 JSON document (last duplicate key wins, "-0" stays -0.0),
// single-pass parser/validator, and canonical writer.

namespace scrydantic::detail::json {

inline constexpr std::size_t max_depth = max_json_depth;

class Value;
struct Member;

using Array = std::span<const Value>;
// Object members in the document arena, sorted by unique key in lexical byte order.
using Object = std::span<const Member>;

// Immutable 32-byte JSON value borrowing string/container/source slices from its
// Document arena; default-constructed is null.
class Value {
public:
  constexpr Value() noexcept = default;

  [[nodiscard]] JsonKind kind() const noexcept;

  [[nodiscard]] bool is_null() const noexcept;

  [[nodiscard]] std::optional<bool> boolean() const noexcept;

  // Any whole number in std::int64_t, negative or non-negative.
  [[nodiscard]] std::optional<std::int64_t> integer() const noexcept;

  // Only for kind() == JsonKind::signed_integer.
  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept;

  // Only for kind() == JsonKind::unsigned_integer.
  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept;

  // Any numeric kind as a double; integers convert to the nearest double.
  [[nodiscard]] std::optional<double> number() const noexcept;

  [[nodiscard]] std::optional<std::string_view> string() const noexcept;

  [[nodiscard]] Array elements() const noexcept;

  [[nodiscard]] Object members() const noexcept;

  [[nodiscard]] std::size_t size() const noexcept;

  // Binary search by key; nullptr if absent or not an object.
  [[nodiscard]] const Value* find(std::string_view key) const noexcept;

  // Source slice from parsed input, or "null" when default-constructed.
  [[nodiscard]] std::string_view source() const noexcept;

  // First repeated key in a preorder walk of this subtree.
  [[nodiscard]] std::optional<json_parse_error> duplicate_error() const;

private:
  friend class Builder;

  union Payload {
    std::uint64_t unsigned_integer;
    std::int64_t signed_integer;
    double number;
    bool boolean;
    const char* text;
    const Value* elements;
    const Member* members;
  };

  // The low byte holds JsonKind and a flag for objects with repeated keys.
  // The upper 56 bits hold length or count.
  static constexpr unsigned int kind_bits = 8;
  static constexpr std::uint64_t duplicate_bit = 0x80U;

  [[nodiscard]] const Member* repeated_key() const noexcept;

  constexpr Value(const JsonKind kind, const std::size_t size,
                  const Payload payload) noexcept
      : payload_{payload}, meta_{(static_cast<std::uint64_t>(size) << kind_bits) |
                                 std::to_underlying(kind)} {}

  [[nodiscard]] constexpr std::size_t extent() const noexcept {
    return static_cast<std::size_t>(meta_ >> kind_bits);
  }

  Payload payload_{};
  // Zero is null (JsonKind::null == 0).
  std::uint64_t meta_{};
  std::string_view source_{};
};

static_assert(sizeof(Value) == 32);
static_assert(std::is_trivially_copyable_v<Value>);

struct Member {
  std::string_view key{};
  Value value{};
};

// Bump arena with non-moving doubling chunks; pointers stay valid across Arena moves.
class Arena {
public:
  // First chunk is allocated lazily on first take().
  explicit Arena(const std::size_t first_chunk) noexcept : next_chunk_{first_chunk} {}

  Arena(Arena&& other) noexcept
      : chunks_{std::exchange(other.chunks_, nullptr)},
        base_{std::exchange(other.base_, nullptr)},
        used_{std::exchange(other.used_, 0)},
        capacity_{std::exchange(other.capacity_, 0)}, next_chunk_{other.next_chunk_} {}

  Arena& operator=(Arena&& other) noexcept {
    if (this != &other) {
      release();
      chunks_ = std::exchange(other.chunks_, nullptr);
      base_ = std::exchange(other.base_, nullptr);
      used_ = std::exchange(other.used_, 0);
      capacity_ = std::exchange(other.capacity_, 0);
      next_chunk_ = other.next_chunk_;
    }
    return *this;
  }

  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;

  ~Arena() { release(); }

  // Uninitialized storage; arena never destroys elements and aligns to chunk_alignment.
  template <class T> [[nodiscard]] T* allocate(const std::size_t count) {
    static_assert(std::is_trivially_destructible_v<T>);
    static_assert(alignof(T) <= chunk_alignment);
    return static_cast<T*>(take(count * sizeof(T), std::align_val_t{alignof(T)}));
  }

private:
  // Cap for geometric chunk growth; larger requests get an exact-sized chunk.
  static constexpr std::size_t max_chunk = std::size_t{1} << 20U;
  static constexpr std::size_t chunk_alignment = alignof(std::max_align_t);

  // Header of a chunk whose payload bytes immediately follow it.
  struct alignas(chunk_alignment) Chunk {
    Chunk* next{};
  };

  [[nodiscard]] void* take(std::size_t bytes, std::align_val_t alignment);
  void add_chunk(std::size_t bytes);
  void release() noexcept;

  Chunk* chunks_{};
  char* base_{};
  std::size_t used_{};
  std::size_t capacity_{};
  std::size_t next_chunk_{};
};

// Root Value paired with the Arena its strings and containers point into.
class Document : public Value {
public:
  Document(const Value root, Arena arena) noexcept
      : Value{root}, arena_{std::move(arena)} {}

private:
  Arena arena_;
};

// First grammar/limit rule broken; reason() maps each to a fixed phrase.
enum class Fault : std::uint8_t {
  empty_input,
  // Text ends inside a value, outside a string.
  end_of_input,
  text_after_value,
  // Bad byte at value start, or invalid literal.
  expected_value,
  expected_key,
  expected_colon,
  expected_comma_or_bracket,
  expected_comma_or_brace,
  // Missing digit after '-', '.', or exponent.
  expected_digit,
  // Double overflow to inf or nonzero underflow to zero.
  number_out_of_range,
  // EOF inside string, escape, or UTF-8 sequence.
  unterminated_string,
  // Unescaped byte < 0x20 inside string.
  control_character,
  // Bad escape, non-hex \u, or unpaired/reversed surrogate.
  invalid_escape,
  invalid_utf8,
  too_deep,
};

// Offset is the first rejected byte (or text.size() on premature EOF), or the token
// start for strings/escapes/UTF-8/numbers/literals; preceding bytes are valid UTF-8.
struct Rejection {
  Fault fault{};
  std::size_t offset{};

  [[nodiscard]] bool operator==(const Rejection&) const = default;
};

[[nodiscard]] std::expected<Document, Rejection> parse(std::string_view text);

// Allocation-free check matching parse(text).has_value().
[[nodiscard]] bool validate(std::string_view text) noexcept;

// Allocation-free Rejection matching parse(text), starting at open container `depth`.
[[nodiscard]] std::optional<Rejection> diagnose(std::string_view text,
                                                std::size_t depth = 0) noexcept;

using Validity = json_validity;

// Like diagnose(text, depth), distinguishing too_deep from other rejections.
[[nodiscard]] Validity check(std::string_view text, std::size_t depth = 0) noexcept;

// Max container nesting depth of `value` (0 for scalars, <= max_depth).
[[nodiscard]] std::size_t nesting(const Value& value) noexcept;

[[nodiscard]] std::string_view reason(Fault fault) noexcept;

// Counts non-continuation UTF-8 bytes (valid for the UTF-8 prefix before rejection).
[[nodiscard]] JsonLocation locate(std::string_view text, std::size_t offset) noexcept;

// Formats "<reason> at line <line>, column <column>".
[[nodiscard]] json_parse_error describe(std::string_view text, Rejection rejection);

void write(const Value& value, std::string& output);

[[nodiscard]] std::string write(const Value& value);

// Appends JSON-quoted string; bytes >= 0x7F pass through unchanged.
void append_quoted(std::string& output, std::string_view text);

[[nodiscard]] std::string quote(std::string_view text);

// Like append_quoted(), returning false with `output` unchanged on invalid UTF-8.
[[nodiscard]] bool append_quoted_utf8(std::string& output, std::string_view text);

} // namespace scrydantic::detail::json
