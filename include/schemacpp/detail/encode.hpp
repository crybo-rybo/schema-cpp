#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <meta>
#include <optional>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Reflected JSON encoder emitting canonical key order and validated UTF-8/depth.
namespace schemacpp::detail {

template <typename Type>
[[nodiscard]] bool write_value(encode_sink& sink, const Type& value, std::size_t depth);

[[gnu::cold, gnu::noinline]] [[nodiscard]] inline bool
nested_too_deep(encode_sink& sink) {
  static constexpr std::string_view reason =
      static_string("is an array or object nested more than " +
                    decimal(max_json_depth) + " deep, so the value cannot be JSON");
  return sink.fail(reason);
}

[[gnu::cold, gnu::noinline]] [[nodiscard]] inline bool not_utf8(encode_sink& sink) {
  return sink.fail("the value holds a string that is not valid UTF-8, so it "
                   "cannot be JSON",
                   true);
}

[[gnu::cold, gnu::noinline]] [[nodiscard]] inline bool
text_too_deep(encode_sink& sink) {
  static constexpr std::string_view reason =
      static_string("the value nests arrays and objects more than " +
                    decimal(max_json_depth) + " deep, so it cannot be JSON");
  return sink.fail(reason, true);
}

// True if std::to_chars text parses as a JSON integer (`-0` does not).
[[nodiscard]] inline bool reads_as_integer(const std::string_view text) {
  if (text.find_first_of(".e") != std::string_view::npos) {
    return false;
  }
  const char* const first = text.data();
  const char* const last = first + text.size();
  if (text.front() == '-') {
    std::int64_t integer{};
    const auto [end, error] = std::from_chars(first, last, integer);
    return error == std::errc{} && end == last && integer != 0;
  }
  std::uint64_t integer{};
  const auto [end, error] = std::from_chars(first, last, integer);
  return error == std::errc{} && end == last;
}

// True when `text` (from std::to_chars) has no exponent and exponent in [-4, 15].
[[nodiscard]] inline bool
is_canonical_positional(const std::string_view text) noexcept {
  const std::size_t start = text.front() == '-' ? 1U : 0U;
  const auto dot = text.find('.', start);
  if (dot == std::string_view::npos) {
    return text.size() - start <= 16U;
  }
  if (dot - start > 16U) {
    return false;
  }
  if (dot - start == 1U && text[start] == '0') {
    std::size_t zeros = 0;
    for (std::size_t i = dot + 1U; i < text.size() && text[i] == '0'; ++i) {
      ++zeros;
    }
    return zeros < 4U;
  }
  return true;
}

inline std::size_t write_digits(char* dest, const char* src,
                                const std::size_t count) noexcept {
  for (std::size_t i = 0; i < count; ++i) {
    dest[i] = src[i];
  }
  return count;
}

inline std::size_t spell_scientific_positional(char* buf, const char* digits,
                                               const std::size_t count,
                                               const int exponent) noexcept {
  std::size_t out = 0;
  if (exponent < 0) {
    buf[out++] = '0';
    buf[out++] = '.';
    for (int z = -exponent - 1; z > 0; --z) {
      buf[out++] = '0';
    }
    return out + write_digits(buf + out, digits, count);
  }
  const auto whole = static_cast<std::size_t>(exponent) + 1U;
  if (count <= whole) {
    out += write_digits(buf + out, digits, count);
    for (std::size_t z = whole - count; z > 0; --z) {
      buf[out++] = '0';
    }
    return out;
  }
  out += write_digits(buf + out, digits, whole);
  buf[out++] = '.';
  return out + write_digits(buf + out, digits + whole, count - whole);
}

// Re-spells scientific `std::to_chars` output (`[-]d[.ddd]e[+-]ee`) in canonical form.
inline void append_canonical_from_scientific(std::string& output,
                                             const std::string_view text,
                                             const std::size_t exp_pos) {
  std::array<char, 32> buf;
  std::size_t out = 0;
  std::size_t pos = 0;
  if (text[0] == '-') {
    buf[out++] = '-';
    pos = 1U;
  }
  std::array<char, 20> digits;
  std::size_t count = 0;
  for (; pos < exp_pos; ++pos) {
    if (text[pos] != '.') {
      digits[count++] = text[pos];
    }
  }
  int exponent = 0;
  for (std::size_t i = exp_pos + 2U; i < text.size(); ++i) {
    exponent = (exponent * 10) + (text[i] - '0');
  }
  if (text[exp_pos + 1U] == '-') {
    exponent = -exponent;
  }
  if (exponent >= -4 && exponent <= 15) {
    out +=
        spell_scientific_positional(buf.data() + out, digits.data(), count, exponent);
  } else {
    buf[out++] = digits[0];
    if (count > 1U) {
      buf[out++] = '.';
      out += write_digits(buf.data() + out, digits.data() + 1U, count - 1U);
    }
    buf[out++] = 'E';
    if (exponent < 0) {
      buf[out++] = '-';
      exponent = -exponent;
    }
    const auto end = std::to_chars(buf.data() + out, buf.data() + buf.size(), exponent);
    out = static_cast<std::size_t>(end.ptr - buf.data());
  }
  output.append(buf.data(), out);
}

template <std::floating_point Float>
void append_canonical_float(std::string& output, const Float value,
                            const std::string_view text) {
  if (reads_as_integer(text)) {
    output.append(text);
    return;
  }
  if constexpr (std::same_as<Float, float>) {
    const auto exp_pos = text.find('e');
    if (exp_pos == std::string_view::npos && is_canonical_positional(text)) {
      output.append(text);
      return;
    }
    if (exp_pos != std::string_view::npos) {
      append_canonical_from_scientific(output, text, exp_pos);
      return;
    }
    double number{};
    static_cast<void>(std::from_chars(text.data(), text.data() + text.size(), number));
    append_canonical_json_number(output, number);
  } else {
    append_canonical_json_number(output, value);
  }
}

template <typename Number>
[[nodiscard]] bool write_number(encode_sink& sink, const Number value) {
  if constexpr (std::floating_point<Number>) {
    if (!std::isfinite(value)) {
      return sink.fail("must be finite");
    }
    if constexpr (std::same_as<Number, double>) {
      if (!sink.spelling.canonical_numbers) {
        append_shortest_json_number(sink.output, value);
        return true;
      }
      // Fast path below 2^53: format once without to_chars + respell.
      constexpr double max_exact_whole = 0x1p53;
      if (std::fabs(value) < max_exact_whole) {
        append_canonical_json_number(sink.output, value);
        return true;
      }
    }
  }
  // 32 bytes fits any 64-bit integer or shortest round-trip double (<= 24 chars).
  std::array<char, 32> buffer;
  const auto written =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  const std::string_view text{buffer.data(), written.ptr};
  if constexpr (std::floating_point<Number>) {
    if (sink.spelling.canonical_numbers) {
      append_canonical_float(sink.output, value, text);
      return true;
    }
  }
  sink.output.append(text);
  return true;
}

[[nodiscard]] inline bool write_string(encode_sink& sink,
                                       const std::string_view value) {
  if (!append_utf8_json_string(sink.output, value)) [[unlikely]] {
    return not_utf8(sink);
  }
  return true;
}

[[nodiscard]] inline bool write_bytes(encode_sink& sink,
                                      const std::span<const std::byte> value) {
  sink.output.push_back('"');
  append_base64(sink.output, value);
  sink.output.push_back('"');
  return true;
}

template <typename Enum>
inline constexpr bool utf8_names_v = std::ranges::all_of(
    declared_enumerators_v<Enum>,
    [](const std::meta::info enumerator) { return is_utf8(json_name_of(enumerator)); });

template <typename Enum>
[[nodiscard]] bool write_enum(encode_sink& sink, const Enum value) {
  if constexpr (!utf8_names_v<Enum>) {
    return not_utf8(sink);
  }
  if (const std::string_view name = lookup_enumerator_name<Enum, true>(value);
      !name.empty()) [[likely]] {
    sink.output.append(name);
    return true;
  }
  return sink.fail("is not a declared enumerator value");
}

[[nodiscard]] constexpr bool has_json_opening(const std::string_view text,
                                              const char opening) noexcept {
  const auto first = text.find_first_not_of(" \t\n\r");
  return first != std::string_view::npos && text[first] == opening;
}

template <typename RawJson>
[[nodiscard]] bool write_json_value(encode_sink& sink, const RawJson& value,
                                    const std::size_t depth) {
  if constexpr (!std::same_as<RawJson, Json>) {
    constexpr bool object = std::same_as<RawJson, JsonObject>;
    if (!has_json_opening(value.text, object ? '{' : '[')) {
      return sink.fail(is_valid_json(value.text)
                           ? (object ? "must be an object" : "must be an array")
                           : "is not valid JSON");
    }
  }
  json_validity validity{};
  if (sink.spelling.canonical_json) {
    validity = append_canonical_json(sink.output, value.text, depth);
  } else {
    validity = check_json(value.text, depth);
    if (validity == json_validity::valid) {
      sink.output.append(value.text);
    }
  }
  if (validity == json_validity::valid) [[likely]] {
    return true;
  }
  // Re-check standalone validity at depth > 0 so invalid JSON reports properly.
  if (validity == json_validity::too_deep && depth != 0 && is_valid_json(value.text)) {
    return text_too_deep(sink);
  }
  return sink.fail("is not valid JSON");
}

consteval std::size_t minimum_field_value_size(const std::meta::info type) {
  const auto kind = kind_of(type);
  if (kind == value_kind::floating) {
    return 14U;
  }
  if (kind == value_kind::integer) {
    return std::meta::size_of(type) >= 8U ? 9U : 4U;
  }
  if (kind == value_kind::boolean) {
    return 5U;
  }
  if (kind == value_kind::enumeration) {
    return 8U;
  }
  if (kind == value_kind::string || kind == value_kind::string_view ||
      is_raw_json(kind)) {
    return 2U;
  }
  return 4U;
}

// Each mandatory key requires quotes, a colon, a separator (or opening brace),
// and its value estimate. Stop at one level so recursive models stay finite.
template <typename Type> consteval std::size_t minimum_object_size() {
  std::size_t bytes = 0;
  for (const auto& field : field_layouts_v<Type>) {
    if (!field.omit_null) {
      bytes +=
          field.key_size + 4U + minimum_field_value_size(value_type_of(field.member));
    }
  }
  return bytes == 0 ? 2U : bytes + 1U;
}

[[nodiscard]] inline bool duplicate_set_item(encode_sink& sink, std::size_t index) {
  static_cast<void>(sink.fail("duplicates an earlier encoded item"));
  return sink.at_element(index);
}

// Scalar values have a natural order independent of the container's comparator.
template <typename Set, typename Write>
[[nodiscard]] bool write_scalar_set(encode_sink& sink, const Set& values, Write write) {
  using Item = typename Set::value_type;
  if constexpr (is_specialization_of(^^Set, ^^std::set)) {
    using Compare = typename Set::key_compare;
    if constexpr (std::same_as<Compare, std::less<Item>> ||
                  std::same_as<Compare, std::less<>>) {
      return visit_positions(values, write);
    }
  }
  std::vector<const Item*> ordered;
  ordered.reserve(values.size());
  for (const auto& item : values) {
    ordered.push_back(std::addressof(item));
  }
  std::ranges::sort(ordered, [](const Item* left, const Item* right) {
    return std::strong_order(*left, *right) < 0;
  });
  for (std::size_t index = 0; index < ordered.size(); ++index) {
    if (index != 0 && *ordered[index - 1] == *ordered[index]) {
      return duplicate_set_item(sink, index);
    }
    if (!write(*ordered[index], index)) {
      return false;
    }
  }
  return true;
}

inline void reserve_extra(std::string& output, const std::size_t extra) {
  const std::size_t current = output.size();
  if (extra <= output.max_size() - current && current + extra > output.capacity()) {
    output.reserve(current + extra);
  }
}

template <typename Type> consteval std::size_t minimum_value_size() {
  if constexpr (kind_of(^^Type) == value_kind::aggregate) {
    return minimum_object_size<Type>();
  } else {
    return minimum_field_value_size(^^Type);
  }
}

template <typename Enum, typename Set>
[[nodiscard]] bool write_enum_set(encode_sink& sink, const Set& values) {
  if constexpr (!utf8_names_v<Enum>) {
    return not_utf8(sink);
  }
  std::array<std::string_view, 16> small{};
  std::vector<std::string_view> large{};
  std::string_view* dest = nullptr;
  const std::size_t n = values.size();
  if (n <= small.size()) {
    dest = small.data();
  } else {
    large.resize(n);
    dest = large.data();
  }
  std::size_t count = 0;
  for (const auto& item : values) {
    const std::string_view name = lookup_enumerator_name<Enum, true>(item);
    if (name.empty()) {
      static_cast<void>(sink.fail("is not a declared enumerator value"));
      return sink.at_element(count);
    }
    dest[count++] = name;
  }
  std::ranges::sort(dest, dest + count);
  for (std::size_t index = 0; index < count; ++index) {
    if (index != 0) {
      if (dest[index] == dest[index - 1]) {
        return duplicate_set_item(sink, index);
      }
      sink.output.push_back(',');
    }
    sink.output.append(dest[index]);
  }
  return true;
}

template <typename Set, typename Write>
[[nodiscard]] bool write_set_items(encode_sink& sink, const Set& values,
                                   const std::size_t depth, Write write) {
  using Item = typename Set::value_type;
  if constexpr (std::is_arithmetic_v<Item> || std::same_as<Item, std::string> ||
                std::same_as<Item, std::string_view>) {
    return write_scalar_set(sink, values, write);
  } else if constexpr (kind_of(^^Item) == value_kind::enumeration) {
    return write_enum_set<Item>(sink, values);
  } else {
    // Encode into one contiguous arena and sort slice ranges (2 allocs vs N+1).
    std::string arena{};
    std::vector<std::pair<std::size_t, std::size_t>> slices{};
    slices.reserve(values.size());
    if (values.size() <= arena.max_size() / minimum_value_size<Item>()) {
      arena.reserve(values.size() * minimum_value_size<Item>());
    }
    encode_sink part{.output = arena, .spelling = sink.spelling};
    for (const auto& item : values) {
      const std::size_t start = arena.size();
      if (!write_value<Item>(part, item, depth)) {
        sink.failure = std::move(part.failure);
        return sink.at_element(slices.size());
      }
      slices.emplace_back(start, arena.size() - start);
    }
    const auto view_of = [&](const std::pair<std::size_t, std::size_t>& slice) {
      return std::string_view{arena.data() + slice.first, slice.second};
    };
    std::ranges::sort(slices, {}, view_of);
    reserve_extra(sink.output, arena.size() + slices.size());
    for (std::size_t index = 0; index < slices.size(); ++index) {
      const std::string_view current = view_of(slices[index]);
      if (index != 0) {
        if (current == view_of(slices[index - 1])) {
          return duplicate_set_item(sink, index);
        }
        sink.output.push_back(',');
      }
      sink.output.append(current);
    }
    return true;
  }
}

template <typename Sequence>
[[nodiscard]] bool write_sequence(encode_sink& sink, const Sequence& value,
                                  const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep(sink);
  }
  if constexpr (kind_of(^^Sequence) == value_kind::sequence) {
    using Item = typename Sequence::value_type;
    constexpr std::size_t stride = minimum_value_size<Item>() + 1U;
    const std::size_t n = value.size();
    const std::size_t tail = depth + 2U;
    const std::size_t avail = sink.output.max_size() - sink.output.size();
    if (n > 0 && avail > tail && n <= (avail - tail) / stride) {
      reserve_extra(sink.output, n * stride + tail);
    }
  }
  sink.output.push_back('[');
  const auto write = [&]<typename Item>(const Item& item, const std::size_t index) {
    if (index != 0) {
      sink.output.push_back(',');
    }
    if (!write_value<Item>(sink, item, depth + 1)) [[unlikely]] {
      return sink.at_element(index);
    }
    return true;
  };
  if constexpr (sequence_kind_of(^^Sequence) == sequence_kind::set) {
    if (!write_set_items(sink, value, depth + 1, write)) {
      return false;
    }
  } else if (!visit_positions(value, write)) {
    return false;
  }
  sink.output.push_back(']');
  return true;
}

[[nodiscard]] inline auto write_entry(encode_sink& sink, const std::size_t depth) {
  return [&sink, depth]<typename Member>(std::string_view key, const Member& mapped) {
    if (!write_string(sink, key)) [[unlikely]] {
      return false;
    }
    sink.output.push_back(':');
    if (!write_value<Member>(sink, mapped, depth + 1)) [[unlikely]] {
      return sink.at_member(key);
    }
    return true;
  };
}

template <typename Map>
[[nodiscard]] bool write_map(encode_sink& sink, const Map& value,
                             const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep(sink);
  }
  constexpr std::size_t stride = minimum_value_size<typename Map::mapped_type>() + 6U;
  const std::size_t n = value.size();
  const std::size_t tail = depth + 2U;
  const std::size_t avail = sink.output.max_size() - sink.output.size();
  if (n > 0 && avail > tail && n <= (avail - tail) / stride) {
    reserve_extra(sink.output, n * stride + tail);
  }
  return append_map_entries(sink.output, value, write_entry(sink, depth));
}

template <typename Type, bool Tagged>
inline constexpr bool utf8_keys_v =
    (!Tagged ||
     (is_utf8(tag_of(^^Type).value_or("")) && is_utf8(tag_key_of(^^Type)))) &&
    std::ranges::all_of(field_layouts_v<Type>, [](const field_layout& field) {
      return is_utf8(field.key_view());
    });

// If the first key is guaranteed to be present, the opening brace and every
// subsequent comma can be emitted with the key. Otherwise the initial run of
// omitted members determines the first separator at runtime.
template <typename Type, bool Tagged>
consteval std::optional<std::string_view> opening_key() {
  constexpr auto fields = field_layouts_v<Type>;
  if constexpr (Tagged) {
    if (fields.empty() || tag_key_of(^^Type) < fields.front().key_view()) {
      return tag_key_of(^^Type);
    }
  }
  if (!fields.empty() && !fields.front().omit_null) {
    return fields.front().key_view();
  }
  return std::nullopt;
}

consteval std::string_view
member_prefix(const std::optional<std::string_view> opening, const std::string_view key,
              const std::optional<std::string_view> tag = {}) {
  std::string text{};
  if (opening) {
    text.push_back(*opening == key ? '{' : ',');
  }
  append_json_string(text, key);
  text.push_back(':');
  if (tag) {
    append_json_string(text, *tag);
  }
  return static_string(text);
}

template <typename Type, bool Tagged>
[[nodiscard]] bool write_fixed_object(encode_sink& sink, const Type& value,
                                      const std::size_t depth) {
  constexpr auto opening = opening_key<Type, Tagged>();
  if constexpr (!opening) {
    sink.output.push_back('{');
  }
  bool first = true;
  const auto emit = [&](const std::string_view prefix) {
    if constexpr (!opening) {
      if (!first) {
        sink.output.push_back(',');
      }
      first = false;
    }
    sink.output.append(prefix);
  };
  [[maybe_unused]] bool tag_pending = Tagged;
  [[maybe_unused]] const auto write_tag = [&] {
    if constexpr (Tagged) {
      if (tag_pending) {
        emit(member_prefix(opening, tag_key_of(^^Type), tag_of(^^Type)));
        tag_pending = false;
      }
    }
  };
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    constexpr std::meta::info member = field.member;
    constexpr std::string_view key = field.key_view();
    if constexpr (Tagged && key > tag_key_of(^^Type)) {
      write_tag();
    }
    const auto& owner = declaring_object<field.path, field.depth>(value);
    bool present = true;
    if constexpr (field.omit_null) {
      present = owner.[:member:].has_value();
    }
    if (present) {
      emit(member_prefix(opening, key));
      using Member = std::remove_cvref_t<decltype(owner.[:member:])>;
      if (!write_value<Member>(sink, owner.[:member:], depth + 1)) [[unlikely]] {
        return sink.at_member(key);
      }
    }
  }
  if constexpr (Tagged) {
    write_tag();
  }
  sink.output.push_back('}');
  return true;
}

template <typename Type, bool Tagged>
[[nodiscard]] bool write_object(encode_sink& sink, const Type& value,
                                const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep(sink);
  }
  if constexpr (!utf8_keys_v<Type, Tagged>) {
    return not_utf8(sink);
  }
  if constexpr (has_extra_v<Type>) {
    return append_object_entries<Type, Tagged>(
        sink.output, value, write_entry(sink, depth),
        [&sink](const std::string_view key) {
          static_cast<void>(sink.fail("conflicts with a declared JSON key"));
          return sink.at_member(key);
        });
  } else {
    return write_fixed_object<Type, Tagged>(sink, value, depth);
  }
}

template <typename Variant>
[[nodiscard]] bool write_variant(encode_sink& sink, const Variant& value,
                                 const std::size_t depth) {
  if (value.valueless_by_exception()) {
    return sink.fail("is a variant left valueless by an exception");
  }
  return std::visit(
      [&sink, depth]<typename Alternative>(const Alternative& alternative) -> bool {
        if constexpr (is_tagged_alternative(^^Alternative)) {
          return write_object<Alternative, true>(sink, alternative, depth);
        } else if constexpr (std::same_as<Alternative, std::monostate>) {
          sink.output.append("null");
          return true;
        } else {
          return write_value<Alternative>(sink, alternative, depth);
        }
      },
      value);
}

template <typename Optional>
[[nodiscard]] bool write_optional(encode_sink& sink, const Optional& value,
                                  const std::size_t depth) {
  if (!value.has_value()) {
    sink.output.append("null");
    return true;
  }
  return write_value<typename Optional::value_type>(sink, *value, depth);
}

template <typename Indirect>
[[nodiscard]] bool write_indirect(encode_sink& sink, const Indirect& value,
                                  const std::size_t depth) {
  if (value.valueless_after_move()) {
    return sink.fail("is a std::indirect left valueless by a move");
  }
  return write_value<typename Indirect::value_type>(sink, *value, depth);
}

template <typename Type>
[[nodiscard]] bool write_leaf(encode_sink& sink, const Type& value,
                              const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::boolean) {
    sink.output.append(value ? "true" : "false");
    return true;
  } else if constexpr (kind == value_kind::integer || kind == value_kind::floating) {
    return write_number(sink, value);
  } else if constexpr (kind == value_kind::string || kind == value_kind::string_view) {
    return write_string(sink, value);
  } else if constexpr (kind == value_kind::bytes || kind == value_kind::bytes_view) {
    return write_bytes(sink, value);
  } else if constexpr (kind == value_kind::literal) {
    sink.output.append(literal_json_v<Type>);
    return true;
  } else if constexpr (is_raw_json(kind)) {
    return write_json_value(sink, value, depth);
  } else {
    return write_enum(sink, value);
  }
}

template <std::size_t Depth = 0, typename Type>
[[nodiscard]] std::size_t size_hint(const Type& value) noexcept;

inline constexpr std::size_t max_hint_depth = 4U;

// Limit the contribution from sampled values. One large first item should
// not reserve its full length for every other item in the collection.
constexpr std::size_t sampled_hint(std::size_t count, std::size_t stride,
                                   std::size_t minimum) {
  constexpr std::size_t limit = 1U << 28;
  constexpr std::size_t allowance = 128U * 1024U;
  if (count > limit / minimum) {
    return 0;
  }
  const auto budget = std::min(limit, count * minimum + allowance);
  return stride <= budget / count ? count * stride + 2U : budget;
}

consteval bool has_variable_size_hint(const value_kind kind) {
  return kind != value_kind::boolean && kind != value_kind::integer &&
         kind != value_kind::floating && kind != value_kind::enumeration &&
         kind != value_kind::literal && kind != value_kind::adapted;
}

template <std::size_t Depth, typename Sequence>
[[nodiscard]] std::size_t sequence_size_hint(const Sequence& value) noexcept {
  using Item = typename Sequence::value_type;
  const std::size_t n = value.size();
  if (n == 0) {
    return 2U;
  }
  constexpr bool variable_item = has_variable_size_hint(kind_of(^^Item));
  if constexpr (Depth < max_hint_depth && variable_item) {
    if (n <= 4U) {
      std::size_t total = 2U;
      for (const auto& item : value) {
        total += size_hint<Depth + 1>(item) + 1U;
      }
      return total;
    }
  }
  std::size_t elem = minimum_value_size<Item>();
  if constexpr (Depth < max_hint_depth && variable_item) {
    std::size_t sample = size_hint<Depth + 1>(*std::ranges::begin(value));
    if constexpr (requires { value[0]; }) {
      const std::size_t s1 = size_hint<Depth + 1>(value[1]);
      const std::size_t s_last = size_hint<Depth + 1>(value[n - 1U]);
      const std::size_t avg = (sample + s1 + s_last + 2U) / 3U;
      sample = avg + (avg >> 4U);
    } else {
      sample += sample >> 3U;
    }
    elem = std::max(elem, sample);
  }
  const std::size_t stride = elem + 1U;
  return sampled_hint(n, stride, minimum_value_size<Item>() + 1U);
}

template <std::size_t Depth, bool OmitNull, std::size_t KeySize, typename Member>
[[nodiscard]] std::size_t member_size_hint(const Member& member) noexcept {
  constexpr auto mkind = kind_of(^^Member);
  if constexpr (mkind == value_kind::string || mkind == value_kind::string_view) {
    return member.size();
  } else if constexpr (is_raw_json(mkind)) {
    return member.text.size();
  } else if constexpr (Depth < max_hint_depth) {
    if constexpr (mkind == value_kind::optional) {
      return member.has_value()
                 ? (OmitNull ? KeySize + 4U : 0U) + size_hint<Depth + 1>(*member)
                 : 0U;
    } else if constexpr (mkind == value_kind::indirect) {
      return member.valueless_after_move() ? 0U : size_hint<Depth + 1>(*member);
    } else if constexpr (mkind == value_kind::aggregate ||
                         mkind == value_kind::sequence || mkind == value_kind::map ||
                         mkind == value_kind::transparent ||
                         mkind == value_kind::variant) {
      return size_hint<Depth + 1>(member);
    }
  }
  return 0U;
}

template <std::size_t Depth, typename Type>
[[nodiscard]] std::size_t aggregate_size_hint(const Type& value) noexcept {
  std::size_t bytes = minimum_object_size<Type>();
  template for (constexpr field_layout field : field_layouts_v<Type>) {
    const auto& owner = declaring_object<field.path, field.depth>(value);
    bytes += member_size_hint<Depth, field.omit_null, field.key_size>(
        owner.[:field.member:]);
  }
  return bytes;
}

template <std::size_t Depth, typename Map>
[[nodiscard]] std::size_t map_size_hint(const Map& value) noexcept {
  const std::size_t n = value.size();
  if (n == 0) {
    return 2U;
  }
  std::size_t elem = minimum_value_size<typename Map::mapped_type>() + 8U;
  if constexpr (Depth < max_hint_depth) {
    const auto& [key, mapped] = *value.begin();
    const std::size_t sample = key.size() + 4U + size_hint<Depth + 1>(mapped);
    elem = std::max(elem, sample + (sample >> 3U));
  }
  return sampled_hint(n, elem, minimum_value_size<typename Map::mapped_type>() + 8U);
}

template <std::size_t Depth, typename Variant>
[[nodiscard]] std::size_t variant_size_hint(const Variant& value) noexcept {
  if constexpr (Depth <= max_hint_depth) {
    if (value.valueless_by_exception()) {
      return 0U;
    }
    return std::visit(
        []<typename Alt>(const Alt& alt) noexcept -> std::size_t {
          if constexpr (std::same_as<Alt, std::monostate>) {
            return 4U;
          } else {
            std::size_t bytes = size_hint<Depth + 1>(alt);
            if constexpr (is_tagged_alternative(^^Alt)) {
              bytes += tag_key_of(^^Alt).size() + tag_of(^^Alt)->size() + 6U;
            }
            return bytes;
          }
        },
        value);
  }
  return 4U;
}

template <std::size_t Depth, typename Type>
[[nodiscard]] std::size_t wrapped_size_hint(const Type& value) noexcept {
  if constexpr (Depth < max_hint_depth) {
    constexpr auto kind = kind_of(^^Type);
    if constexpr (kind == value_kind::transparent) {
      return size_hint<Depth + 1>(value.[:transparent_member_of(^^Type):]);
    } else if constexpr (kind == value_kind::optional) {
      return value.has_value() ? size_hint<Depth + 1>(*value) : 4U;
    } else {
      return value.valueless_after_move() ? 0U : size_hint<Depth + 1>(*value);
    }
  }
  return 4U;
}

template <std::size_t Depth, typename Type>
[[nodiscard]] std::size_t size_hint(const Type& value) noexcept {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::aggregate) {
    return aggregate_size_hint<Depth>(value);
  } else if constexpr (kind == value_kind::sequence) {
    return sequence_size_hint<Depth>(value);
  } else if constexpr (kind == value_kind::map) {
    return map_size_hint<Depth>(value);
  } else if constexpr (kind == value_kind::string || kind == value_kind::string_view) {
    return value.size() + 2U;
  } else if constexpr (is_raw_json(kind)) {
    return value.text.size();
  } else if constexpr (kind == value_kind::transparent ||
                       kind == value_kind::optional || kind == value_kind::indirect) {
    return wrapped_size_hint<Depth>(value);
  } else if constexpr (kind == value_kind::variant) {
    return variant_size_hint<Depth>(value);
  } else {
    return minimum_value_size<Type>();
  }
}

template <typename Type>
bool write_value(encode_sink& sink, const Type& value, const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind <= value_kind::enumeration) {
    return write_leaf<Type>(sink, value, depth);
  } else if constexpr (kind == value_kind::optional) {
    return write_optional(sink, value, depth);
  } else if constexpr (kind == value_kind::indirect) {
    return write_indirect(sink, value, depth);
  } else if constexpr (kind == value_kind::sequence || kind == value_kind::tuple) {
    return write_sequence(sink, value, depth);
  } else if constexpr (kind == value_kind::map) {
    return write_map(sink, value, depth);
  } else if constexpr (kind == value_kind::variant) {
    return write_variant(sink, value, depth);
  } else if constexpr (kind == value_kind::adapted) {
    auto wire = adapter<Type>::to_wire(value);
    if (!wire) {
      const auto& error = wire.error();
      return sink.fail(error.message.empty() ? unexplained_rejection
                                             : std::string_view{error.message});
    }
    using Wire = typename adapter<Type>::wire_type;
    if (const std::size_t hint = size_hint<0>(*wire); hint > 0) {
      const std::size_t remaining = sink.output.capacity() - sink.output.size();
      reserve_extra(sink.output, hint + std::max(remaining, depth + 2U));
    }
    return write_value<Wire>(sink, *wire, depth);
  } else if constexpr (kind == value_kind::transparent) {
    constexpr std::meta::info member = transparent_member_of(^^Type);
    using Inner = std::remove_cvref_t<decltype(value.[:member:])>;
    return write_value<Inner>(sink, value.[:member:], depth);
  } else {
    return write_object<Type, false>(sink, value, depth);
  }
}

// `Type` is cv/ref-stripped for value writers; failures are host-only.
template <typename Type>
[[nodiscard]] Result<Json> encode_value(const Type& value,
                                        const encode_spelling spelling = {}) {
  using Value = std::remove_cvref_t<Type>;
  std::string output{};
  if (const std::size_t hint = size_hint<0>(value); hint > 0) {
    reserve_extra(output, hint);
  }
  encode_sink sink{.output = output, .spelling = spelling};
  if (!write_value<Value>(sink, value, 0)) [[unlikely]] {
    return std::unexpected(std::move(sink).error());
  }
  return Json{.text = std::move(output)};
}

// Compile-time alias classification for `encode_into` output-aliasing checks.
enum class alias_kind : std::uint8_t {
  none,
  inline_only,
  indirect_or_view,
};

consteval alias_kind combine_alias(const alias_kind a, const alias_kind b) {
  return static_cast<alias_kind>(
      std::max(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)));
}

consteval alias_kind alias_kind_of(std::meta::info reflected,
                                   std::vector<std::meta::info>& visited);

consteval alias_kind aggregate_alias_kind(const std::meta::info type,
                                          std::vector<std::meta::info>& visited) {
  if (std::ranges::contains(visited, type)) {
    return alias_kind::indirect_or_view;
  }
  visited.push_back(type);
  alias_kind result = alias_kind::none;
  for (const auto member : data_members_of(type, true)) {
    if (std::meta::is_reference_type(std::meta::type_of(member))) {
      result = alias_kind::indirect_or_view;
      break;
    }
    result = combine_alias(result, alias_kind_of(std::meta::type_of(member), visited));
    if (result == alias_kind::indirect_or_view) {
      break;
    }
  }
  visited.pop_back();
  return result;
}

consteval alias_kind composite_alias_kind(const value_kind kind,
                                          const std::meta::info type,
                                          std::vector<std::meta::info>& visited) {
  if (kind == value_kind::sequence) {
    const auto elem = alias_kind_of(element_of(type), visited);
    const auto seq = sequence_kind_of(type);
    return elem == alias_kind::none
               ? alias_kind::none
               : (seq == sequence_kind::exact || seq == sequence_kind::bounded
                      ? elem
                      : alias_kind::indirect_or_view);
  }
  if (kind == value_kind::tuple) {
    alias_kind result = alias_kind::none;
    for (const auto item : std::meta::template_arguments_of(type)) {
      if (std::meta::is_reference_type(item)) {
        return alias_kind::indirect_or_view;
      }
      result = combine_alias(result, alias_kind_of(item, visited));
    }
    return result;
  }
  if (kind == value_kind::variant) {
    alias_kind result = alias_kind::none;
    for (const auto alt : alternatives_of(type)) {
      if (alternative_kind_of(alt) != alternative_kind::null) {
        result = combine_alias(result, alias_kind_of(alt, visited));
      }
    }
    return result;
  }
  const auto member = transparent_member_of(type);
  return std::meta::is_reference_type(std::meta::type_of(member))
             ? alias_kind::indirect_or_view
             : alias_kind_of(std::meta::type_of(member), visited);
}

consteval alias_kind alias_kind_of(const std::meta::info reflected,
                                   std::vector<std::meta::info>& visited) {
  const auto type = plain_type(reflected);
  const auto kind = kind_of(type);
  if (is_raw_json(kind)) {
    return alias_kind::inline_only;
  }
  switch (kind) {
  case value_kind::string:
    return alias_kind::inline_only;
  case value_kind::string_view:
  case value_kind::bytes_view:
  case value_kind::adapted:
  case value_kind::map:
    return alias_kind::indirect_or_view;
  case value_kind::optional:
    return alias_kind_of(element_of(type), visited);
  case value_kind::indirect:
    return alias_kind_of(element_of(type), visited) == alias_kind::none
               ? alias_kind::none
               : alias_kind::indirect_or_view;
  case value_kind::sequence:
  case value_kind::tuple:
  case value_kind::variant:
  case value_kind::transparent:
    return composite_alias_kind(kind, type, visited);
  case value_kind::aggregate:
    return aggregate_alias_kind(type, visited);
  default:
    return alias_kind::none;
  }
}

template <typename Type>
inline constexpr alias_kind alias_kind_v = [] consteval {
  std::vector<std::meta::info> visited{};
  return alias_kind_of(^^Type, visited);
}();

[[nodiscard]] inline bool pointer_in_range(const void* needle, const void* first,
                                           const void* last) noexcept {
  const std::less<const void*> less{};
  return !less(needle, first) && less(needle, last);
}

// A later member can refer to the buffer or view its old storage. Check
// before the first append can change the member or invalidate that view.
template <typename Type>
[[nodiscard]] bool references_output(const Type& value, const std::string& output,
                                     std::size_t depth);

template <typename Type>
[[nodiscard]] bool container_references_output(const Type& value,
                                               const std::string& output,
                                               const std::size_t depth) {
  if (depth == max_json_depth) {
    return false;
  }
  if constexpr (kind_of(^^Type) == value_kind::aggregate) {
    if constexpr (has_extra_v<Type>) {
      if (references_output(extra_store(value), output, depth)) {
        return true;
      }
    }
    template for (constexpr field_layout field : field_layouts_v<Type>) {
      const auto& owner = declaring_object<field.path, field.depth>(value);
      if (references_output(owner.[:field.member:], output, depth + 1)) {
        return true;
      }
    }
    return false;
  } else if constexpr (kind_of(^^Type) == value_kind::map) {
    // A key is written after the opening brace, so it can alias the output too.
    return std::ranges::any_of(value, [&](const auto& entry) {
      return references_output(entry.first, output, depth + 1) ||
             references_output(entry.second, output, depth + 1);
    });
  } else if constexpr (kind_of(^^Type) == value_kind::sequence &&
                       sequence_kind_of(^^Type) != sequence_kind::set) {
    if constexpr (alias_kind_v<typename Type::value_type> == alias_kind::inline_only) {
      return pointer_in_range(std::addressof(output), value.data(),
                              value.data() + value.size());
    } else {
      return !visit_positions(value, [&](const auto& item, std::size_t) {
        return !references_output(item, output, depth + 1);
      });
    }
  } else {
    return !visit_positions(value, [&](const auto& item, std::size_t) {
      return !references_output(item, output, depth + 1);
    });
  }
}

[[nodiscard]] inline bool views_output(const void* const data,
                                       const std::string& output) noexcept {
  const std::less<const void*> less{};
  return !less(data, output.data()) && !less(output.data() + output.size(), data);
}

template <typename Type>
[[nodiscard]] bool references_output(const Type& value, const std::string& output,
                                     const std::size_t depth) {
  constexpr auto alias = alias_kind_v<std::remove_cvref_t<Type>>;
  if constexpr (alias == alias_kind::none) {
    return false;
  } else if constexpr (alias == alias_kind::inline_only) {
    return pointer_in_range(std::addressof(output), std::addressof(value),
                            std::addressof(value) + 1);
  } else {
    constexpr auto kind = kind_of(^^Type);
    if constexpr (kind == value_kind::string_view || kind == value_kind::bytes_view) {
      return views_output(value.data(), output);
    } else if constexpr (kind == value_kind::optional) {
      return value.has_value() && references_output(*value, output, depth);
    } else if constexpr (kind == value_kind::indirect) {
      return !value.valueless_after_move() && references_output(*value, output, depth);
    } else if constexpr (kind == value_kind::variant) {
      return !value.valueless_by_exception() &&
             std::visit(
                 [&](const auto& item) {
                   return references_output(item, output, depth);
                 },
                 value);
    } else if constexpr (kind == value_kind::adapted) {
      // A converter can read private state that aliases the destination.
      return true;
    } else if constexpr (kind == value_kind::transparent) {
      return references_output(value.[:transparent_member_of(^^Type):], output, depth);
    } else {
      return container_references_output(value, output, depth);
    }
  }
}

template <typename Type>
[[nodiscard]] Status append_value(const Type& value, std::string& output,
                                  const encode_spelling spelling = {}) {
  using Value = std::remove_cvref_t<Type>;
  if (references_output(value, output, 0)) [[unlikely]] {
    auto encoded = encode_value<Value>(value, spelling);
    if (!encoded) {
      return std::unexpected(std::move(encoded).error());
    }
    output.append(encoded->text);
    return {};
  }

  const auto start = output.size();
  if (const std::size_t hint = size_hint<0>(value); hint > 0) {
    reserve_extra(output, hint);
  }
  encode_sink sink{.output = output, .spelling = spelling};
  try {
    if (write_value<Value>(sink, value, 0)) [[likely]] {
      return {};
    }
  } catch (...) {
    output.resize(start);
    throw;
  }
  output.resize(start);
  return std::unexpected(std::move(sink).error());
}

} // namespace schemacpp::detail
