// Property fuzz target for Scrydantic's JSON core (src/json/document.hpp). For every
// input it asserts that
//   - validate() and compact_json() accept exactly what parse() accepts, and
//     diagnose() rejects what parse() rejects at the same byte for the same
//     reason, with only valid UTF-8 before that byte;
//   - compact_json() is idempotent and its output parses to the same tree;
//   - an accepted document's canonical text parses, validates, and describes the
//     same tree: the same kinds, keys, strings, and numeric values, where a
//     whole-valued double such as 1.0 may come back as the equal integer 1,
//     since canonical text spells it that way;
//   - canonicalization is idempotent: the canonical text writes back as itself;
//   - pretty output compacts back to that exact canonical text;
//   - every object's keys are strictly increasing and find() reaches each one;
//   - quoting the raw input yields a JSON string that, when it parses at all,
//     holds exactly the input, and always parses when the input is ASCII;
//   - the checked string writer writes that same string exactly when it parses,
//     which is exactly when the input is UTF-8, and otherwise writes nothing;
//   - an accepted document's canonical text is accepted inside as many open
//     arrays and objects as its nesting leaves room for, and one more is too
//     deep.

#include "json/document.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <print>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>

namespace {

namespace json = scrydantic::detail::json;

// Reports a broken property with the input that broke it, printable ASCII as
// itself and every other byte, '%' included, as %HH, then aborts.
[[noreturn]] void fail(const std::string_view what, const std::string_view input) {
  std::string shown{};
  for (const char character : input) {
    const auto byte = static_cast<unsigned char>(character);
    if (byte >= 0x20U && byte < 0x7FU && byte != '%') {
      shown.push_back(character);
    } else {
      shown += std::format("%{:02X}", byte);
    }
  }
  std::println(stderr, "json fuzz: {}\ninput ({} bytes): {}", what, input.size(),
               shown);
  std::abort();
}

[[nodiscard]] bool is_numeric(const scrydantic::JsonKind kind) {
  return kind == scrydantic::JsonKind::signed_integer ||
         kind == scrydantic::JsonKind::unsigned_integer ||
         kind == scrydantic::JsonKind::number;
}

// A double and an integer are the same number only when the double is whole and
// converts to exactly that integer.
[[nodiscard]] bool double_equals_integer(const double value,
                                         const json::Value& integer) {
  constexpr double two_pow_63 = 9223372036854775808.0;
  if (value != std::trunc(value)) {
    return false;
  }
  if (const auto unsigned_value = integer.unsigned_integer()) {
    return value >= 0.0 && value < 2.0 * two_pow_63 &&
           static_cast<std::uint64_t>(value) == *unsigned_value;
  }
  const auto signed_value = integer.signed_integer();
  return signed_value && value >= -two_pow_63 && value < two_pow_63 &&
         static_cast<std::int64_t>(value) == *signed_value;
}

[[nodiscard]] bool same_number(const json::Value& left, const json::Value& right) {
  const auto left_number = left.number();
  const auto right_number = right.number();
  if (!left_number || !right_number) {
    return false;
  }
  const bool left_double = left.kind() == scrydantic::JsonKind::number;
  const bool right_double = right.kind() == scrydantic::JsonKind::number;
  if (left_double && right_double) {
    return std::bit_cast<std::uint64_t>(*left_number) ==
           std::bit_cast<std::uint64_t>(*right_number);
  }
  if (left_double) {
    return double_equals_integer(*left_number, right);
  }
  if (right_double) {
    return double_equals_integer(*right_number, left);
  }
  return left.kind() == right.kind() &&
         left.signed_integer() == right.signed_integer() &&
         left.unsigned_integer() == right.unsigned_integer();
}

[[nodiscard]] bool same_tree(const json::Value& left, const json::Value& right);

// `left` and `right` are both arrays or both objects, so of the two loops one
// has nothing to visit.
[[nodiscard]] bool same_containers(const json::Value& left, const json::Value& right) {
  if (left.size() != right.size()) {
    return false;
  }
  const auto right_elements = right.elements();
  std::size_t index = 0;
  for (const auto& element : left.elements()) {
    if (!same_tree(element, right_elements[index++])) {
      return false;
    }
  }
  const auto right_members = right.members();
  index = 0;
  for (const auto& [key, value] : left.members()) {
    const auto& [right_key, right_value] = right_members[index++];
    if (key != right_key || !same_tree(value, right_value)) {
      return false;
    }
  }
  return true;
}

bool same_tree(const json::Value& left, const json::Value& right) {
  if (is_numeric(left.kind()) || is_numeric(right.kind())) {
    return is_numeric(left.kind()) && is_numeric(right.kind()) &&
           same_number(left, right);
  }
  if (left.kind() != right.kind()) {
    return false;
  }
  if (left.kind() == scrydantic::JsonKind::array ||
      left.kind() == scrydantic::JsonKind::object) {
    return same_containers(left, right);
  }
  return left.boolean() == right.boolean() && left.string() == right.string();
}

void check_objects(const json::Value& value, const std::string_view input) {
  for (const auto& element : value.elements()) {
    check_objects(element, input);
  }
  const auto members = value.members();
  for (std::size_t index = 0; index < members.size(); ++index) {
    const auto& [key, member] = members[index];
    if (index > 0 && !(members[index - 1].key < key)) {
      fail("object keys are not strictly increasing", input);
    }
    if (value.find(key) != &member) {
      fail("find() misses a member", input);
    }
    check_objects(member, input);
  }
}

[[nodiscard]] bool is_ascii(const std::string_view text) {
  return std::ranges::all_of(text, [](const char character) {
    return static_cast<unsigned char>(character) < 0x80U;
  });
}

// parse()'s rejection of `input`: diagnose() must make the same one, and its
// offset must lie within the input after nothing but valid UTF-8, whose code
// points describe() counts.
void check_rejection(const json::Rejection& rejection, const std::string_view input) {
  if (json::diagnose(input) != rejection) {
    fail("diagnose disagrees with parse about a rejection", input);
  }
  if (rejection.offset > input.size()) {
    fail("a rejection lies past the end of the input", input);
  }
  // Quoting passes bytes from 0x80 up through unchanged, so the quoted text
  // parses exactly when they are valid UTF-8.
  if (!json::validate(json::quote(input.substr(0, rejection.offset)))) {
    fail("the bytes before a rejection are not valid UTF-8", input);
  }
  const auto error = json::describe(input, rejection);
  if (error.description.empty() || error.location.offset != rejection.offset) {
    fail("a rejection has no description", input);
  }
}

void check_quoting(const std::string_view input) {
  const auto quoted = json::quote(input);
  const auto parsed = json::parse(quoted);
  if (parsed ? parsed->string() != input : is_ascii(input)) {
    fail("a quoted string does not read back as itself", input);
  }
  // Quoting passes bytes from 0x80 up through unchanged, so the quoted text
  // parses exactly when the input is UTF-8: what the checked writer decides.
  std::string checked{"kept"};
  const bool written = json::append_quoted_utf8(checked, input);
  if (written != parsed.has_value() ||
      scrydantic::detail::is_utf8(input) != parsed.has_value()) {
    fail("the checked string writer disagrees with the parser about UTF-8", input);
  }
  if (checked != (written ? "kept" + quoted : std::string{"kept"})) {
    fail("the checked string writer wrote something other than the quoted string",
         input);
  }
}

void check_duplicates(const json::Value& original, const json::Value& compacted,
                      const std::string_view input) {
  const auto duplicate = original.duplicate_error();
  if (duplicate.has_value() != compacted.duplicate_error().has_value()) {
    fail("compaction changed duplicate key detection", input);
  }
  if (duplicate && input.substr(duplicate->location.offset, 1) != "\"") {
    fail("duplicate key location does not point to a quote", input);
  }
}

// The canonical text of `document` nests exactly as deep as it does: it stands
// inside as many open containers as that leaves room for, and no more.
void check_depth(const json::Value& document, const std::string_view input) {
  const auto canonical = json::write(document);
  // Zero indentation bounds the output size linearly even for deep inputs.
  const auto pretty = scrydantic::detail::pretty_json({.text = canonical}, 0);
  if (scrydantic::compact_json(pretty.text) != canonical) {
    fail("pretty output changed a JSON token", input);
  }
  const auto nesting = json::nesting(document);
  if (nesting > json::max_depth) {
    fail("a document nests deeper than the parser accepts", input);
  }
  const auto room = json::max_depth - nesting;
  if (json::diagnose(canonical, room)) {
    fail("canonical text is refused where its nesting fits", input);
  }
  const auto past = json::diagnose(canonical, room + 1);
  if (nesting == 0 ? past.has_value() : !past || past->fault != json::Fault::too_deep) {
    fail("canonical text is not too deep one level past where it fits", input);
  }
}

void check_borrowed(const std::string_view input,
                    const std::expected<json::Document, json::Rejection>& parsed) {
  scrydantic::detail::json_input scratch;
  const auto borrowed = scratch.parse(input);
  if (borrowed.has_value() != parsed.has_value()) {
    fail("borrowed parse disagrees with owning parse", input);
  }
  if (borrowed) {
    if (borrowed->source() != parsed->source() ||
        borrowed->to_json().text != json::write(*parsed)) {
      fail("borrowed input describes a different tree", input);
    }
  } else if (borrowed.error().location.offset != parsed.error().offset) {
    fail("borrowed and owning parse disagree on the rejected byte", input);
  }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      const std::size_t size) {
  const auto input = std::string_view{reinterpret_cast<const char*>(data), size};
  check_quoting(input);

  const auto parsed = json::parse(input);
  check_borrowed(input, parsed);
  const auto compacted = scrydantic::compact_json(input);
  if (parsed.has_value() != json::validate(input)) {
    fail("validate disagrees with parse", input);
  }
  if (!parsed) {
    if (compacted) {
      fail("compact_json accepted text that parse rejected", input);
    }
    check_rejection(parsed.error(), input);
    return 0;
  }
  if (!compacted) {
    fail("compact_json rejected text that parse accepted", input);
  }
  check_objects(*parsed, input);

  const auto reparsed_compact = json::parse(*compacted);
  if (!reparsed_compact || !same_tree(*parsed, *reparsed_compact)) {
    fail("compacted text describes a different tree", input);
  }
  check_duplicates(*parsed, *reparsed_compact, input);
  if (scrydantic::compact_json(*compacted) != compacted) {
    fail("compaction is not idempotent", input);
  }

  const auto canonical = json::write(*parsed);
  const auto reparsed = json::parse(canonical);
  if (!reparsed || !json::validate(canonical) || reparsed->duplicate_error()) {
    fail("canonical text does not parse", input);
  }
  if (!same_tree(*parsed, *reparsed)) {
    fail("canonical text describes a different tree", input);
  }
  if (json::write(*reparsed) != canonical) {
    fail("canonicalization is not idempotent", input);
  }
  check_depth(*parsed, input);
  return 0;
}
