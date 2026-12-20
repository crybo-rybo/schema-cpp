#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <schemacpp/detail/json_bytes.hpp>
#include <schemacpp/detail/json_compact.hpp>
#include <schemacpp/detail/json_utf.hpp>
#include <schemacpp/error.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace schemacpp {

namespace detail {
class json_node;
struct json_document_header;
void retain_json_document(json_document_header* owner) noexcept;
void release_json_document(json_document_header* owner) noexcept;
} // namespace detail

/// Unvalidated serialized JSON boundary value (validated by consuming operations).
struct Json {
  std::string text{};
};

/// Unvalidated serialized JSON object boundary value (validated by consuming
/// operations).
struct JsonObject {
  std::string text{"{}"};
};

/// Unvalidated serialized JSON array boundary value (validated by consuming
/// operations).
struct JsonArray {
  std::string text{"[]"};
};

/// Optional checks after the JSON grammar has been accepted.
struct JsonParseOptions {
  /// Reject repeated decoded names within an object. Otherwise the last wins.
  bool reject_duplicate_keys{};
};

/// Kind of a JSON value observed through JsonView.
enum class JsonKind : std::uint8_t {
  /// JSON null, and the kind of a default-constructed JsonView.
  null,
  boolean,
  /// Negative whole number fitting int64_t.
  signed_integer,
  /// Non-negative whole number fitting uint64_t.
  unsigned_integer,
  /// Fractional, exponent, or `-0` numeric value.
  number,
  string,
  array,
  object,
};

/// Maximum array/object nesting depth accepted on parse or encode.
inline constexpr std::size_t max_json_depth = 256;

/// Human-readable enumerator name for a JsonKind.
[[nodiscard]] constexpr std::string_view to_string(const JsonKind kind) noexcept {
  switch (kind) {
  case JsonKind::null:
    return "null";
  case JsonKind::boolean:
    return "boolean";
  case JsonKind::signed_integer:
    return "signed_integer";
  case JsonKind::unsigned_integer:
    return "unsigned_integer";
  case JsonKind::number:
    return "number";
  case JsonKind::string:
    return "string";
  case JsonKind::array:
    return "array";
  case JsonKind::object:
    return "object";
  }
  std::unreachable();
}

/// A borrowed JSON value yielded by elements() or members(). Keep a JsonView
/// of the document or a range obtained from one alive. Nested ranges obtained
/// from a JsonRef also borrow the document.
class JsonRef final {
public:
  [[nodiscard]] JsonKind kind() const noexcept;
  [[nodiscard]] bool is_null() const noexcept { return kind() == JsonKind::null; }
  [[nodiscard]] bool is_bool() const noexcept { return kind() == JsonKind::boolean; }
  [[nodiscard]] bool is_integer() const noexcept {
    const auto type = kind();
    return type == JsonKind::signed_integer || type == JsonKind::unsigned_integer;
  }
  [[nodiscard]] bool is_number() const noexcept {
    const auto type = kind();
    return type == JsonKind::signed_integer || type == JsonKind::unsigned_integer ||
           type == JsonKind::number;
  }
  [[nodiscard]] bool is_string() const noexcept { return kind() == JsonKind::string; }
  [[nodiscard]] bool is_array() const noexcept { return kind() == JsonKind::array; }
  [[nodiscard]] bool is_object() const noexcept { return kind() == JsonKind::object; }
  [[nodiscard]] bool empty() const noexcept;

  [[nodiscard]] std::optional<bool> boolean() const noexcept;
  [[nodiscard]] std::optional<std::int64_t> integer() const noexcept;
  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept;
  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept;
  [[nodiscard]] std::optional<double> number() const noexcept;
  [[nodiscard]] std::optional<std::string_view> string() const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] std::optional<JsonRef> at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<std::string_view>
  key_at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<JsonRef> value_at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<JsonRef> find(std::string_view name) const noexcept;
  [[nodiscard]] std::optional<JsonRef> at_pointer(std::string_view pointer) const;
  [[nodiscard]] auto elements() const;
  [[nodiscard]] auto members() const;
  [[nodiscard]] std::size_t depth() const noexcept;
  [[nodiscard]] std::string_view source() const noexcept;
  [[nodiscard]] Json to_json() const;
  void to_json_into(std::string& output) const;
  [[nodiscard]] Json to_pretty_json(std::size_t indent = 2) const;
  [[nodiscard]] bool operator==(const JsonRef& other) const noexcept;

private:
  friend class detail::json_node;
  friend class JsonView;
  explicit JsonRef(const void* value) noexcept : value_{value} {}
  [[nodiscard]] JsonRef ref() const noexcept { return *this; }
  [[nodiscard]] JsonRef element(std::size_t index) const noexcept;
  [[nodiscard]] std::pair<std::string_view, JsonRef>
  member(std::size_t index) const noexcept;

  template <JsonKind Kind, typename Handle> class children;

  const void* value_;
};

// A range holds its parent once. The iterator only borrows the parent and
// cannot be obtained from a temporary range outside a range-for loop.
template <JsonKind Kind, typename Handle> class JsonRef::children {
  class cursor {
  public:
    using value_type = std::conditional_t<Kind == JsonKind::array, JsonRef,
                                          std::pair<std::string_view, JsonRef>>;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::input_iterator_tag;
    using iterator_concept = std::random_access_iterator_tag;

    cursor() = default;
    cursor(JsonRef parent, std::size_t index) noexcept
        : parent_(parent), index_(index) {}

    [[nodiscard]] value_type operator*() const noexcept {
      if constexpr (Kind == JsonKind::array) {
        return parent_.element(index_);
      } else {
        return parent_.member(index_);
      }
    }

    [[nodiscard]] value_type operator[](const difference_type offset) const noexcept {
      return *(*this + offset);
    }

    cursor& operator++() noexcept {
      ++index_;
      return *this;
    }
    cursor operator++(int) noexcept {
      const auto old = *this;
      ++*this;
      return old;
    }
    cursor& operator--() noexcept {
      --index_;
      return *this;
    }
    cursor operator--(int) noexcept {
      const auto old = *this;
      --*this;
      return old;
    }
    cursor& operator+=(const difference_type offset) noexcept {
      index_ = static_cast<std::size_t>(static_cast<difference_type>(index_) + offset);
      return *this;
    }
    cursor& operator-=(const difference_type offset) noexcept {
      index_ = static_cast<std::size_t>(static_cast<difference_type>(index_) - offset);
      return *this;
    }
    [[nodiscard]] friend cursor operator+(cursor it,
                                          const difference_type offset) noexcept {
      it += offset;
      return it;
    }
    [[nodiscard]] friend cursor operator+(const difference_type offset,
                                          cursor it) noexcept {
      it += offset;
      return it;
    }
    [[nodiscard]] friend cursor operator-(cursor it,
                                          const difference_type offset) noexcept {
      it -= offset;
      return it;
    }
    [[nodiscard]] friend difference_type operator-(const cursor& left,
                                                   const cursor& right) noexcept {
      return static_cast<difference_type>(left.index_) -
             static_cast<difference_type>(right.index_);
    }
    [[nodiscard]] bool operator==(const cursor& other) const noexcept {
      return index_ == other.index_ && parent_.value_ == other.parent_.value_;
    }
    [[nodiscard]] std::strong_ordering operator<=>(const cursor& other) const noexcept {
      return index_ <=> other.index_;
    }

  private:
    JsonRef parent_{nullptr};
    std::size_t index_{};
  };

public:
  explicit children(const Handle& parent) noexcept : parent_{parent} {}

  [[nodiscard]] std::size_t size() const noexcept {
    return parent_.kind() == Kind ? parent_.size() : 0;
  }
  [[nodiscard]] bool empty() const noexcept { return size() == 0; }
  [[nodiscard]] cursor begin() const& noexcept { return {parent_.ref(), 0}; }
  [[nodiscard]] cursor end() const& noexcept { return {parent_.ref(), size()}; }
  cursor begin() const&& = delete;
  cursor end() const&& = delete;

private:
  Handle parent_;
};

inline auto JsonRef::elements() const {
  return children<JsonKind::array, JsonRef>{*this};
}
inline auto JsonRef::members() const {
  return children<JsonKind::object, JsonRef>{*this};
}

/// Read-only shared handle into a parsed immutable JSON document (object keys in
/// lexicographic order).
class JsonView final {
public:
  JsonView() noexcept = default;
  JsonView(const JsonView& other) noexcept
      : value_{other.value_}, owner_{other.owner_} {
    if (owner_ != nullptr) {
      detail::retain_json_document(owner_);
    }
  }
  JsonView(JsonView&& other) noexcept
      : value_{std::exchange(other.value_, nullptr)},
        owner_{std::exchange(other.owner_, nullptr)} {}
  JsonView& operator=(const JsonView& other) noexcept {
    if (this != &other) {
      if (other.owner_ != nullptr) {
        detail::retain_json_document(other.owner_);
      }
      if (owner_ != nullptr) {
        detail::release_json_document(owner_);
      }
      value_ = other.value_;
      owner_ = other.owner_;
    }
    return *this;
  }
  JsonView& operator=(JsonView&& other) noexcept {
    if (this != &other) {
      if (owner_ != nullptr) {
        detail::release_json_document(owner_);
      }
      value_ = std::exchange(other.value_, nullptr);
      owner_ = std::exchange(other.owner_, nullptr);
    }
    return *this;
  }
  ~JsonView() {
    if (owner_ != nullptr) {
      detail::release_json_document(owner_);
    }
  }

  /// Parses JSON text; on failure returns an Error with 1-based line/code-point column
  /// and empty `issues` (see docs/guide.md for reason strings).
  [[nodiscard]] static Result<JsonView> parse(std::string_view text,
                                              JsonParseOptions options = {});

  /// Parses `json.text`, as parse(std::string_view) does.
  [[nodiscard]] static Result<JsonView> parse(const Json& json,
                                              JsonParseOptions options = {});

  [[nodiscard]] JsonKind kind() const noexcept { return ref().kind(); }
  [[nodiscard]] bool is_null() const noexcept { return ref().is_null(); }
  [[nodiscard]] bool is_bool() const noexcept { return ref().is_bool(); }
  /// Both integer kinds, including values above the signed 64-bit limit.
  [[nodiscard]] bool is_integer() const noexcept { return ref().is_integer(); }
  /// Includes integer, fractional and exponent spellings.
  [[nodiscard]] bool is_number() const noexcept { return ref().is_number(); }
  [[nodiscard]] bool is_string() const noexcept { return ref().is_string(); }
  [[nodiscard]] bool is_array() const noexcept { return ref().is_array(); }
  [[nodiscard]] bool is_object() const noexcept { return ref().is_object(); }
  /// True for null, an empty string, an empty array or an empty object.
  [[nodiscard]] bool empty() const noexcept { return ref().empty(); }

  [[nodiscard]] std::optional<bool> boolean() const noexcept { return ref().boolean(); }
  /// Reads either integer kind when the value fits int64_t.
  [[nodiscard]] std::optional<std::int64_t> integer() const noexcept {
    return ref().integer();
  }
  [[nodiscard]] std::optional<std::int64_t> signed_integer() const noexcept {
    return ref().signed_integer();
  }
  [[nodiscard]] std::optional<std::uint64_t> unsigned_integer() const noexcept {
    return ref().unsigned_integer();
  }
  [[nodiscard]] std::optional<double> number() const noexcept { return ref().number(); }
  [[nodiscard]] std::optional<std::string_view> string() const noexcept {
    return ref().string();
  }
  [[nodiscard]] std::size_t size() const noexcept { return ref().size(); }

  [[nodiscard]] std::optional<JsonView> at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<std::string_view>
  key_at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<JsonView> value_at(std::size_t index) const noexcept;
  [[nodiscard]] std::optional<JsonView> find(std::string_view name) const noexcept;

  /// RFC 6901 string form. Malformed pointers and missing values return nullopt.
  [[nodiscard]] std::optional<JsonView> at_pointer(std::string_view pointer) const;

  /// A range of borrowed JsonRef elements. Empty for non-arrays.
  [[nodiscard]] auto elements() const {
    return JsonRef::children<JsonKind::array, JsonView>{*this};
  }
  /// A range of (key, JsonRef) pairs in sorted key order. Empty for non-objects.
  [[nodiscard]] auto members() const {
    return JsonRef::children<JsonKind::object, JsonView>{*this};
  }

  /// Nesting depth of the canonicalized value.
  [[nodiscard]] std::size_t depth() const noexcept { return ref().depth(); }
  /// Original unformatted JSON slice from the parsed input.
  [[nodiscard]] std::string_view source() const noexcept { return ref().source(); }
  /// Canonical JSON with sorted keys.
  [[nodiscard]] Json to_json() const { return ref().to_json(); }
  /// Appends canonical JSON with sorted keys directly into `output`.
  void to_json_into(std::string& output) const { ref().to_json_into(output); }
  /// Canonical spelling with line breaks and indent spaces per level.
  [[nodiscard]] Json to_pretty_json(std::size_t indent = 2) const {
    return ref().to_pretty_json(indent);
  }
  [[nodiscard]] bool operator==(const JsonView& other) const noexcept {
    return ref() == other.ref();
  }
  [[nodiscard]] bool operator==(const JsonRef& other) const noexcept {
    return ref() == other;
  }

private:
  friend class detail::json_node;
  friend class JsonRef;

  JsonView(const void* value, detail::json_document_header* owner) noexcept
      : value_{value}, owner_{owner} {}
  [[nodiscard]] JsonRef ref() const noexcept { return JsonRef{value_}; }
  [[nodiscard]] std::optional<JsonView>
  own(std::optional<JsonRef> child) const noexcept;

  const void* value_{};
  detail::json_document_header* owner_{};
};

/// Quotes and escapes UTF-8 text as a JSON string literal.
[[nodiscard]] std::string escape_json_string(std::string_view value);

/// Formats a double as canonical JSON (`null` for non-finite; differs from encode() on
/// whole doubles >= 2^53).
[[nodiscard]] std::string format_json_number(double value);

/// Checks in one allocation-free pass that `text` is one valid double-representable
/// JSON value within max_json_depth.
[[nodiscard]] bool is_valid_json(std::string_view text) noexcept;

/// Checks in one allocation-free pass that `text` is valid UTF-8 (including empty
/// text, control characters, quotes, and embedded NULs; not a JSON grammar check).
[[nodiscard]] constexpr bool is_valid_utf8(const std::string_view text) noexcept {
  return detail::is_utf8(text);
}

/// Drops whitespace between JSON tokens while preserving keys, duplicates, escapes, and
/// numbers; returns empty if invalid.
[[nodiscard]] constexpr std::optional<std::string>
compact_json(const std::string_view text) {
  return detail::compact_json(text, max_json_depth);
}

/// Encodes raw bytes using the standard RFC 4648 base64 alphabet with `=` padding.
[[nodiscard]] constexpr std::string
encode_base64(const std::span<const std::byte> bytes) {
  return detail::encode_base64(bytes);
}

/// Decodes strict RFC 4648 padded base64 text; returns empty on characters outside
/// the standard alphabet, missing/misplaced padding, or non-zero trailing pad bits.
[[nodiscard]] constexpr std::optional<std::vector<std::byte>>
decode_base64(const std::string_view text) {
  return detail::decode_base64(text);
}

} // namespace schemacpp
