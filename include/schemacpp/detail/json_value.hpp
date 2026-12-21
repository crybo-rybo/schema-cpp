#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace schemacpp::detail {

// The caller adds its own message prefix and, for decoding, a root issue.
struct json_parse_error {
  std::string description{};
  JsonLocation location{};
  JsonErrorKind kind{};
};

} // namespace schemacpp::detail

// Shared layout for the compiled JSON core and the reflected decoder. Public
// JsonView handles continue to own a type-erased document.
namespace schemacpp::detail::json {

class Value;
struct Member;

using Array = std::span<const Value>;
// Object members in the document arena, sorted by unique key in lexical byte order.
using Object = std::span<const Member>;

// Immutable 32-byte JSON value borrowing string/container/source slices from its
// input and arena. A default-constructed value is null.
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

  // The low byte holds JsonKind and duplicate flags (local and subtree).
  // The upper 56 bits hold length or count.
  static constexpr unsigned int kind_bits = 8;
  static constexpr std::uint64_t duplicate_bit = 0x80U;
  static constexpr std::uint64_t subtree_duplicate_bit = 0x40U;
  static constexpr std::uint64_t any_duplicate_mask =
      duplicate_bit | subtree_duplicate_bit;
  static constexpr std::uint64_t kind_mask = 0x3FU;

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

inline JsonKind Value::kind() const noexcept {
  return static_cast<JsonKind>(meta_ & kind_mask);
}

inline bool Value::is_null() const noexcept { return kind() == JsonKind::null; }

inline std::optional<bool> Value::boolean() const noexcept {
  if (kind() != JsonKind::boolean) {
    return std::nullopt;
  }
  return payload_.boolean;
}

inline std::optional<std::int64_t> Value::integer() const noexcept {
  switch (kind()) {
  case JsonKind::signed_integer:
    return payload_.signed_integer;
  case JsonKind::unsigned_integer:
    if (payload_.unsigned_integer <=
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
      return static_cast<std::int64_t>(payload_.unsigned_integer);
    }
    return std::nullopt;
  default:
    return std::nullopt;
  }
}

inline std::optional<std::int64_t> Value::signed_integer() const noexcept {
  if (kind() != JsonKind::signed_integer) {
    return std::nullopt;
  }
  return payload_.signed_integer;
}

inline std::optional<std::uint64_t> Value::unsigned_integer() const noexcept {
  if (kind() != JsonKind::unsigned_integer) {
    return std::nullopt;
  }
  return payload_.unsigned_integer;
}

inline std::optional<double> Value::number() const noexcept {
  switch (kind()) {
  case JsonKind::number:
    return payload_.number;
  case JsonKind::unsigned_integer:
    return static_cast<double>(payload_.unsigned_integer);
  case JsonKind::signed_integer:
    return static_cast<double>(payload_.signed_integer);
  default:
    return std::nullopt;
  }
}

inline std::optional<std::string_view> Value::string() const noexcept {
  if (kind() != JsonKind::string) {
    return std::nullopt;
  }
  return std::string_view{payload_.text, extent()};
}

inline Array Value::elements() const noexcept {
  if (kind() != JsonKind::array) {
    return {};
  }
  return {payload_.elements, extent()};
}

inline Object Value::members() const noexcept {
  if (kind() != JsonKind::object) {
    return {};
  }
  return {payload_.members, extent()};
}

inline std::size_t Value::size() const noexcept {
  const JsonKind held = kind();
  return held == JsonKind::array || held == JsonKind::object ? extent() : 0;
}

[[nodiscard]] inline int fast_compare_key(const std::string_view left,
                                          const std::string_view right) noexcept {
  const std::size_t common = std::min(left.size(), right.size());
  if (common != 0 && left[0] != right[0]) {
    return static_cast<unsigned char>(left[0]) < static_cast<unsigned char>(right[0])
               ? -1
               : 1;
  }
  if (common > 1U) {
    const int cmp = std::memcmp(left.data(), right.data(), common);
    if (cmp != 0) {
      return cmp;
    }
  }
  if (left.size() < right.size()) {
    return -1;
  }
  return left.size() > right.size() ? 1 : 0;
}

inline const Value* Value::find(const std::string_view key) const noexcept {
  const Object all = members();
  if (all.size() <= 6U) {
    for (const auto& entry : all) {
      if (entry.key.size() == key.size() &&
          (key.empty() ||
           (entry.key[0] == key[0] &&
            (key.size() == 1U ||
             std::memcmp(entry.key.data(), key.data(), key.size()) == 0)))) {
        return &entry.value;
      }
    }
    return nullptr;
  }
  std::size_t low = 0;
  std::size_t high = all.size();
  while (low < high) {
    const std::size_t mid = low + ((high - low) >> 1U);
    const int cmp = fast_compare_key(all[mid].key, key);
    if (cmp == 0) {
      return &all[mid].value;
    }
    if (cmp < 0) {
      low = mid + 1U;
    } else {
      high = mid;
    }
  }
  return nullptr;
}

inline std::string_view Value::source() const noexcept {
  return source_.empty() ? std::string_view{"null"} : source_;
}

// A number or boolean with no surrounding space. The node borrows its
// source slice from text, like a scalar in the surrounding document.
[[nodiscard]] bool parse_scalar(std::string_view text, Value& out);

} // namespace schemacpp::detail::json
