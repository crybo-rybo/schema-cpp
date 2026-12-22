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
#include <limits>
#include <memory>
#include <meta>
#include <optional>
#include <schemacpp/detail/failure.hpp>
#include <schemacpp/detail/json_compact.hpp>
#include <schemacpp/detail/json_number.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/detail/model.hpp>
#include <schemacpp/encode_options.hpp>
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

[[nodiscard]] inline bool nested_too_deep(encode_sink& sink) {
  return sink.fail("is an array or object nested more than " +
                   std::to_string(max_json_depth) +
                   " deep, so the value cannot be JSON");
}

[[nodiscard]] inline bool not_utf8(encode_sink& sink) {
  return sink.fail("the value holds a string that is not valid UTF-8, so it "
                   "cannot be JSON",
                   true);
}

[[nodiscard]] inline bool text_too_deep(encode_sink& sink) {
  return sink.fail("the value nests arrays and objects more than " +
                       std::to_string(max_json_depth) + " deep, so it cannot be JSON",
                   true);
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

template <typename Number>
[[nodiscard]] bool write_number(encode_sink& sink, const Number value) {
  // 32 bytes fits any 64-bit integer or shortest round-trip double (<= 24 chars).
  std::array<char, 32> buffer{};
  const auto spelled = [&](const auto number, const auto... format) {
    const auto written =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), number, format...);
    return std::string_view{buffer.data(), written.ptr};
  };
  if constexpr (std::floating_point<Number>) {
    if (!std::isfinite(value)) {
      return sink.fail("must be finite");
    }
    const auto magnitude = std::fabs(value);
    constexpr auto limit =
        static_cast<Number>(std::uint64_t{1} << std::numeric_limits<Number>::digits);
    if (magnitude >= static_cast<Number>(1e-4) && magnitude < limit) {
      // Most numbers: here the shortest fixed form is the canonical one.
      const auto whole = static_cast<std::int64_t>(value);
      sink.output.append(static_cast<Number>(whole) == value
                             ? spelled(whole)
                             : spelled(value, std::chars_format::fixed));
      return true;
    }
    if constexpr (std::same_as<Number, float>) {
      append_canonical_json_number(sink.output, written_number(value));
      return true;
    } else if (magnitude < limit || !reads_as_integer(spelled(value))) {
      append_canonical_json_number(sink.output, value);
      return true;
    }
  }
  sink.output.append(spelled(value));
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
  template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
    if (value == [:enumerator:]) {
      sink.output.append(quoted(json_name_of(enumerator)));
      return true;
    }
  }
  return sink.fail("is not a declared enumerator value");
}

[[nodiscard]] constexpr bool has_json_opening(const std::string_view text,
                                              const char opening) noexcept {
  const auto first = text.find_first_not_of(" \t\n\r");
  return first != std::string_view::npos && text[first] == opening;
}

[[nodiscard]] inline json_validity
append_json(encode_sink& sink, const std::string_view text, const std::size_t depth) {
  if (sink.json == JsonSpelling::canonical) {
    return append_canonical_json(sink.output, text, depth);
  }
  const auto validity = check_json(text, depth);
  if (validity != json_validity::valid) {
    return validity;
  }
  if (sink.json == JsonSpelling::verbatim) {
    sink.output.append(text);
  } else {
    append_compact(sink.output, text);
  }
  return json_validity::valid;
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
  const auto validity = append_json(sink, value.text, depth);
  if (validity == json_validity::valid) [[likely]] {
    return true;
  }
  // Re-check standalone validity at depth > 0 so invalid JSON reports properly.
  if (validity == json_validity::too_deep && depth != 0 && is_valid_json(value.text)) {
    return text_too_deep(sink);
  }
  return sink.fail("is not valid JSON");
}

// Each mandatory key requires quotes, a colon, at least one byte of value
// and a separator (the first separator is the opening brace). Stop at one
// level so recursive models have a finite, cheap lower bound.
template <typename Type> consteval std::size_t minimum_object_size() {
  std::size_t bytes = 0;
  for (const auto& field : field_layouts_v<Type>) {
    if (!field.omit_null) {
      bytes += field.key_size + 5;
    }
  }
  return bytes == 0 ? 2 : bytes + 1;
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

template <typename Set, typename Write>
[[nodiscard]] bool write_set_items(encode_sink& sink, const Set& values,
                                   const std::size_t depth, Write write) {
  using Item = typename Set::value_type;
  if constexpr (std::is_arithmetic_v<Item> || std::same_as<Item, std::string> ||
                std::same_as<Item, std::string_view>) {
    return write_scalar_set(sink, values, write);
  } else {
    // Arbitrary elements can lack operator<, or two distinct C++ values
    // can serialize identically. Encode just once, then order by JSON bytes.
    std::vector<std::string> encoded;
    encoded.reserve(values.size());
    for (const auto& item : values) {
      encode_sink part{.output = encoded.emplace_back(), .json = sink.json};
      if (!write_value<Item>(part, item, depth)) {
        sink.failure = std::move(part.failure);
        return sink.at_element(encoded.size() - 1);
      }
    }
    std::ranges::sort(encoded);
    for (std::size_t index = 0; index < encoded.size(); ++index) {
      if (index != 0) {
        if (encoded[index] == encoded[index - 1]) {
          return duplicate_set_item(sink, index);
        }
        sink.output.push_back(',');
      }
      sink.output.append(encoded[index]);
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
  // Every item except the first also needs a comma. Count the opening
  // bracket in place of that first comma and avoid overflowing size_t.
  if constexpr (kind_of(^^Sequence) == value_kind::sequence) {
    using Item = typename Sequence::value_type;
    if constexpr (kind_of(^^Item) == value_kind::aggregate) {
      constexpr auto stride = minimum_object_size<Item>() + 1;
      if (value.size() <= (sink.output.max_size() - sink.output.size()) / stride) {
        sink.output.reserve(sink.output.size() + value.size() * stride);
      }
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
      auto& error = wire.error();
      return sink.fail(error.message.empty() ? std::string{unexplained_rejection}
                                             : std::move(error.message));
    }
    return write_value<typename adapter<Type>::wire_type>(sink, *wire, depth);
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
                                        const EncodeOptions& options = {}) {
  using Value = std::remove_cvref_t<Type>;
  std::string output{};
  if constexpr (kind_of(^^Value) == value_kind::aggregate) {
    output.reserve(minimum_object_size<Value>());
  }
  encode_sink sink{.output = output, .json = options.json};
  if (options.indent && options.json == JsonSpelling::verbatim) {
    sink.json = JsonSpelling::compact;
  }
  if (!write_value<Value>(sink, value, 0)) [[unlikely]] {
    return std::unexpected(std::move(sink).error());
  }
  Json written{.text = std::move(output)};
  return options.indent ? pretty_json(std::move(written), *options.indent) : written;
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
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::string) {
    return std::addressof(value) == std::addressof(output);
  } else if constexpr (kind == value_kind::string_view ||
                       kind == value_kind::bytes_view) {
    return views_output(value.data(), output);
  } else if constexpr (is_raw_json(kind)) {
    return std::addressof(value.text) == std::addressof(output);
  } else if constexpr (kind <= value_kind::enumeration) {
    return false;
  } else if constexpr (kind == value_kind::optional) {
    return value.has_value() && references_output(*value, output, depth);
  } else if constexpr (kind == value_kind::indirect) {
    return !value.valueless_after_move() && references_output(*value, output, depth);
  } else if constexpr (kind == value_kind::variant) {
    return !value.valueless_by_exception() &&
           std::visit(
               [&](const auto& item) { return references_output(item, output, depth); },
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

template <typename Type>
[[nodiscard]] Status append_value(const Type& value, std::string& output,
                                  const EncodeOptions& options) {
  using Value = std::remove_cvref_t<Type>;
  if (options.indent || references_output(value, output, 0)) [[unlikely]] {
    auto encoded = encode_value<Value>(value, options);
    if (!encoded) {
      return std::unexpected(std::move(encoded).error());
    }
    output.append(encoded->text);
    return {};
  }

  const auto start = output.size();
  encode_sink sink{.output = output, .json = options.json};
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
