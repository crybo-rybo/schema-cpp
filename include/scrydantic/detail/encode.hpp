#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <scrydantic/detail/failure.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Reflected JSON encoder emitting canonical key order and validated UTF-8/depth.
namespace scrydantic::detail {

// verbatim: to_chars floats & raw Json; canonical: matches JsonView::to_json().
enum class spelling : std::uint8_t {
  verbatim,
  canonical,
};

template <typename Type, spelling Spelling = spelling::verbatim>
[[nodiscard]] encode_result<void> write_value(std::string& output, const Type& value,
                                              std::size_t depth);

// Callers check depth inline and call this only on failure (returning
// encode_result<void> per container cost 2% on encode benchmarks).
[[nodiscard]] inline std::unexpected<encode_failure> nested_too_deep() {
  return encode_fail("is an array or object nested more than " +
                     std::to_string(max_json_depth) +
                     " deep, so the value cannot be JSON");
}

[[nodiscard]] inline std::unexpected<encode_failure> not_utf8() {
  return encode_fail_whole("the value holds a string that is not valid UTF-8, so it "
                           "cannot be JSON");
}

[[nodiscard]] inline std::unexpected<encode_failure> text_too_deep() {
  return encode_fail_whole("the value nests arrays and objects more than " +
                           std::to_string(max_json_depth) +
                           " deep, so it cannot be JSON");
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

template <std::floating_point Float>
void append_canonical_float(std::string& output, const Float value,
                            const std::string_view text) {
  if (reads_as_integer(text)) {
    output.append(text);
    return;
  }
  double number{};
  if constexpr (std::same_as<Float, double>) {
    number = value;
  } else {
    // Cannot fail: `text` is std::to_chars' output for a finite float.
    static_cast<void>(std::from_chars(text.data(), text.data() + text.size(), number));
  }
  append_canonical_json_number(output, number);
}

template <spelling Spelling, typename Number>
[[nodiscard]] encode_result<void> write_number(std::string& output,
                                               const Number value) {
  if constexpr (std::floating_point<Number>) {
    if (!std::isfinite(value)) {
      return encode_fail("must be finite");
    }
  }
  if constexpr (Spelling == spelling::canonical && std::same_as<Number, double>) {
    // Fast path below 2^53: format once without to_chars + respell.
    constexpr double max_exact_whole = 0x1p53;
    if (std::fabs(value) < max_exact_whole) {
      append_canonical_json_number(output, value);
      return {};
    }
  }
  // 32 bytes fits any 64-bit integer or shortest round-trip double (<= 24 chars).
  std::array<char, 32> buffer{};
  const auto written =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  const std::string_view text{buffer.data(), written.ptr};
  if constexpr (Spelling == spelling::canonical && std::floating_point<Number>) {
    append_canonical_float(output, value, text);
  } else {
    output.append(text);
  }
  return {};
}

[[nodiscard]] inline encode_result<void> write_string(std::string& output,
                                                      const std::string_view value) {
  if (!append_utf8_json_string(output, value)) [[unlikely]] {
    return not_utf8();
  }
  return {};
}

template <typename Enum>
inline constexpr bool utf8_names_v = std::ranges::all_of(
    declared_enumerators_v<Enum>,
    [](const std::meta::info enumerator) { return is_utf8(json_name_of(enumerator)); });

template <typename Enum>
[[nodiscard]] encode_result<void> write_enum(std::string& output, const Enum value) {
  if constexpr (!utf8_names_v<Enum>) {
    return not_utf8();
  }
  template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
    if (value == [:enumerator:]) {
      output.append(quoted(json_name_of(enumerator)));
      return {};
    }
  }
  return encode_fail("is not a declared enumerator value");
}

template <spelling Spelling>
[[nodiscard]] encode_result<void>
write_json_value(std::string& output, const Json& value, const std::size_t depth) {
  json_validity validity{};
  if constexpr (Spelling == spelling::canonical) {
    validity = append_canonical_json(output, value.text, depth);
  } else {
    validity = check_json(value.text, depth);
    if (validity == json_validity::valid) {
      output.append(value.text);
    }
  }
  if (validity == json_validity::valid) [[likely]] {
    return {};
  }
  // Re-check standalone validity at depth > 0 so invalid JSON reports properly.
  if (validity == json_validity::too_deep && depth != 0 && is_valid_json(value.text)) {
    return text_too_deep();
  }
  return encode_fail("is not valid JSON");
}

template <spelling Spelling, typename Sequence>
[[nodiscard]] encode_result<void>
write_sequence(std::string& output, const Sequence& value, const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep();
  }
  output.push_back('[');
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (index != 0) {
      output.push_back(',');
    }
    if (auto status = write_value<typename Sequence::value_type, Spelling>(
            output, value[index], depth + 1);
        !status) {
      return std::unexpected(at_element(std::move(status.error()), index));
    }
  }
  output.push_back(']');
  return {};
}

// Emits keys in canonical order directly if iterates_in_key_order, else sorts ptrs.
template <spelling Spelling, typename Map>
[[nodiscard]] encode_result<void> write_map(std::string& output, const Map& value,
                                            const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep();
  }
  using Entry = typename Map::value_type;
  bool first = true;
  const auto write_entry = [&output, &first,
                            depth](const Entry& entry) -> encode_result<void> {
    if (!first) {
      output.push_back(',');
    }
    first = false;
    if (auto status = write_string(output, entry.first); !status) {
      return status;
    }
    output.push_back(':');
    if (auto status = write_value<typename Map::mapped_type, Spelling>(
            output, entry.second, depth + 1);
        !status) {
      return std::unexpected(at_member(std::move(status.error()), entry.first));
    }
    return {};
  };
  output.push_back('{');
  if constexpr (iterates_in_key_order(^^Map)) {
    for (const Entry& entry : value) {
      if (auto status = write_entry(entry); !status) {
        return status;
      }
    }
  } else {
    std::vector<const Entry*> entries{};
    entries.reserve(value.size());
    for (const Entry& entry : value) {
      entries.push_back(&entry);
    }
    std::ranges::sort(entries, {}, [](const Entry* const entry) {
      return std::string_view{entry->first};
    });
    for (const Entry* const entry : entries) {
      if (auto status = write_entry(*entry); !status) {
        return status;
      }
    }
  }
  output.push_back('}');
  return {};
}

template <typename Type, bool Tagged>
inline constexpr bool utf8_keys_v =
    (!Tagged ||
     (is_utf8(tag_of(^^Type).value_or("")) && is_utf8(tag_key_of(^^Type)))) &&
    std::ranges::all_of(field_layouts_v<Type>, [](const field_layout& field) {
      return is_utf8(field.key_view());
    });

template <typename Type, bool Tagged, spelling Spelling>
[[nodiscard]] encode_result<void> write_object(std::string& output, const Type& value,
                                               const std::size_t depth) {
  if (depth == max_json_depth) [[unlikely]] {
    return nested_too_deep();
  }
  if constexpr (!utf8_keys_v<Type, Tagged>) {
    return not_utf8();
  }
  output.push_back('{');
  bool first = true;
  const auto separate = [&output, &first] {
    if (!first) {
      output.push_back(',');
    }
    first = false;
  };
  // Unused when Tagged is false.
  [[maybe_unused]] bool tag_pending = Tagged;
  [[maybe_unused]] const auto write_tag = [&] {
    if constexpr (Tagged) {
      if (tag_pending) {
        separate();
        output.append(tag_member(^^Type));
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
      separate();
      output.append(member_prefix(key));
      using Member = std::remove_cvref_t<decltype(owner.[:member:])>;
      if (auto status =
              write_value<Member, Spelling>(output, owner.[:member:], depth + 1);
          !status) {
        return std::unexpected(at_member(std::move(status.error()), key));
      }
    }
  }
  if constexpr (Tagged) {
    write_tag();
  }
  output.push_back('}');
  return {};
}

template <spelling Spelling, typename Variant>
[[nodiscard]] encode_result<void>
write_variant(std::string& output, const Variant& value, const std::size_t depth) {
  if (value.valueless_by_exception()) {
    return encode_fail("is a variant left valueless by an exception");
  }
  return std::visit(
      [&output, depth]<typename Alternative>(
          const Alternative& alternative) -> encode_result<void> {
        if constexpr (is_tagged_alternative(^^Alternative)) {
          return write_object<Alternative, true, Spelling>(output, alternative, depth);
        } else if constexpr (std::same_as<Alternative, std::monostate>) {
          output.append("null");
          return {};
        } else {
          return write_value<Alternative, Spelling>(output, alternative, depth);
        }
      },
      value);
}

template <spelling Spelling, typename Optional>
[[nodiscard]] encode_result<void>
write_optional(std::string& output, const Optional& value, const std::size_t depth) {
  if (!value.has_value()) {
    output.append("null");
    return {};
  }
  return write_value<typename Optional::value_type, Spelling>(output, *value, depth);
}

template <spelling Spelling, typename Indirect>
[[nodiscard]] encode_result<void>
write_indirect(std::string& output, const Indirect& value, const std::size_t depth) {
  if (value.valueless_after_move()) {
    return encode_fail("is a std::indirect left valueless by a move");
  }
  return write_value<typename Indirect::value_type, Spelling>(output, *value, depth);
}

template <typename Type, spelling Spelling>
[[nodiscard]] encode_result<void> write_leaf(std::string& output, const Type& value,
                                             const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind == value_kind::boolean) {
    output.append(value ? "true" : "false");
    return {};
  } else if constexpr (kind == value_kind::integer || kind == value_kind::floating) {
    return write_number<Spelling>(output, value);
  } else if constexpr (kind == value_kind::string || kind == value_kind::string_view) {
    return write_string(output, value);
  } else if constexpr (kind == value_kind::json) {
    return write_json_value<Spelling>(output, value, depth);
  } else {
    return write_enum(output, value);
  }
}

template <typename Type, spelling Spelling>
encode_result<void> write_value(std::string& output, const Type& value,
                                const std::size_t depth) {
  constexpr auto kind = kind_of(^^Type);
  if constexpr (kind <= value_kind::enumeration) {
    return write_leaf<Type, Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::optional) {
    return write_optional<Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::indirect) {
    return write_indirect<Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::vector || kind == value_kind::array) {
    return write_sequence<Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::map) {
    return write_map<Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::variant) {
    return write_variant<Spelling>(output, value, depth);
  } else if constexpr (kind == value_kind::transparent) {
    constexpr std::meta::info member = transparent_member_of(^^Type);
    using Inner = std::remove_cvref_t<decltype(value.[:member:])>;
    return write_value<Inner, Spelling>(output, value.[:member:], depth);
  } else {
    return write_object<Type, false, Spelling>(output, value, depth);
  }
}

// `Type` is cv/ref-stripped for value writers; failures are host-only.
template <typename Type, spelling Spelling = spelling::verbatim>
[[nodiscard]] Result<Json> encode_value(const Type& value) {
  std::string output{};
  if (auto status = write_value<std::remove_cvref_t<Type>, Spelling>(output, value, 0);
      !status) {
    return std::unexpected(encode_failure_error(std::move(status.error())));
  }
  return Json{.text = std::move(output)};
}

} // namespace scrydantic::detail
