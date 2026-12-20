#include "json/core.hpp" // IWYU pragma: keep

#include "json/document.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace schemacpp {
namespace {

using detail::json::Member;
using detail::json::Value;

// The public handles keep the document types out of json.hpp. A default
// JsonView and a moved-from JsonView both represent null.
[[nodiscard]] const Value& node(const void* const value) noexcept {
  static constexpr Value null{};
  return value == nullptr ? null : *static_cast<const Value*>(value);
}

// Converting the integer to double could incorrectly identify neighbors above
// 2^53. Check the floating-point value first, including the exclusive upper
// bounds on conversions to signed and unsigned 64-bit integers.
[[nodiscard]] bool equals_integer(const std::optional<double> number,
                                  const Value& other) noexcept {
  if (!number || std::trunc(*number) != *number) {
    return false;
  }
  if (const auto negative = other.signed_integer()) {
    return *number >= -0x1p63 && *number < 0 &&
           static_cast<std::int64_t>(*number) == *negative;
  }
  if (const auto natural = other.unsigned_integer()) {
    return *number >= 0 && *number < 0x1p64 &&
           static_cast<std::uint64_t>(*number) == *natural;
  }
  return false;
}

[[nodiscard]] bool equivalent(const Value& left, const Value& right) noexcept {
  if (&left == &right) {
    return true;
  }
  if (left.kind() != right.kind()) {
    if (left.kind() == JsonKind::number) {
      return equals_integer(left.number(), right);
    }
    return right.kind() == JsonKind::number && equals_integer(right.number(), left);
  }
  switch (left.kind()) {
  case JsonKind::null:
    return true;
  case JsonKind::boolean:
    return left.boolean() == right.boolean();
  case JsonKind::signed_integer:
    return left.signed_integer() == right.signed_integer();
  case JsonKind::unsigned_integer:
    return left.unsigned_integer() == right.unsigned_integer();
  case JsonKind::number:
    return left.number() == right.number();
  case JsonKind::string:
    return left.string() == right.string();
  case JsonKind::array:
    return std::ranges::equal(left.elements(), right.elements(), equivalent);
  case JsonKind::object:
    return std::ranges::equal(left.members(), right.members(),
                              [](const Member& a, const Member& b) {
                                return a.key == b.key && equivalent(a.value, b.value);
                              });
  }
  std::unreachable();
}

[[nodiscard]] std::optional<std::size_t>
pointer_index(const std::string_view token) noexcept {
  if (token.empty() || (token.size() > 1 && token.front() == '0')) {
    return std::nullopt;
  }
  std::size_t index = 0;
  const auto* const begin = token.data();
  const auto* const end = begin + token.size();
  const auto parsed = std::from_chars(begin, end, index);
  if (parsed.ec != std::errc{} || parsed.ptr != end) {
    return std::nullopt;
  }
  return index;
}

[[nodiscard]] std::optional<std::string_view> pointer_key(const std::string_view token,
                                                          std::string& storage) {
  if (!token.contains('~')) {
    return token;
  }
  storage.clear();
  for (std::size_t i = 0; i < token.size(); ++i) {
    if (token[i] != '~') {
      storage.push_back(token[i]);
      continue;
    }
    ++i;
    if (i == token.size() || (token[i] != '0' && token[i] != '1')) {
      return std::nullopt;
    }
    storage.push_back(token[i] == '0' ? '~' : '/');
  }
  return storage;
}

} // namespace

std::expected<JsonView, detail::json_parse_error>
detail::json_node::parse(const std::string_view text) {
  auto parsed = detail::json::parse_shared(text);
  if (!parsed) {
    return std::unexpected(detail::json::describe(text, parsed.error()));
  }
  return JsonView{parsed->first, parsed->second};
}

Result<JsonView> JsonView::parse(const std::string_view text,
                                 const JsonParseOptions options) {
  auto parsed = detail::json_node::parse(text);
  if (parsed && options.reject_duplicate_keys) {
    if (auto error = detail::json_node{*parsed}.duplicate_error()) {
      parsed = std::unexpected(std::move(*error));
    }
  }
  return std::move(parsed).transform_error([](const detail::json_parse_error& error) {
    auto message = "JSON text is not valid: " + error.description;
    return Error{.message = message,
                 .model_message = std::move(message),
                 .location = error.location,
                 .json_error = error.kind};
  });
}

Result<JsonView> JsonView::parse(const Json& json, const JsonParseOptions options) {
  return parse(std::string_view{json.text}, options);
}

JsonKind JsonRef::kind() const noexcept { return node(value_).kind(); }

bool JsonRef::empty() const noexcept {
  const Value& target = node(value_);
  switch (target.kind()) {
  case JsonKind::null:
    return true;
  case JsonKind::string:
    return target.string().value_or(std::string_view{}).empty();
  case JsonKind::array:
  case JsonKind::object:
    return target.size() == 0;
  default:
    return false;
  }
}

std::optional<bool> JsonRef::boolean() const noexcept { return node(value_).boolean(); }

std::optional<std::int64_t> JsonRef::integer() const noexcept {
  return node(value_).integer();
}

std::optional<std::int64_t> JsonRef::signed_integer() const noexcept {
  return node(value_).signed_integer();
}

std::optional<std::uint64_t> JsonRef::unsigned_integer() const noexcept {
  return node(value_).unsigned_integer();
}

std::optional<double> JsonRef::number() const noexcept { return node(value_).number(); }

std::optional<std::string_view> JsonRef::string() const noexcept {
  return node(value_).string();
}

std::size_t JsonRef::size() const noexcept { return node(value_).size(); }

JsonRef JsonRef::element(const std::size_t index) const noexcept {
  return JsonRef{&node(value_).elements()[index]};
}

std::pair<std::string_view, JsonRef>
JsonRef::member(const std::size_t index) const noexcept {
  const auto& entry = node(value_).members()[index];
  return {entry.key, JsonRef{&entry.value}};
}

std::optional<JsonRef> JsonRef::at(const std::size_t index) const noexcept {
  if (index >= node(value_).elements().size()) {
    return std::nullopt;
  }
  return element(index);
}

std::optional<std::string_view>
JsonRef::key_at(const std::size_t index) const noexcept {
  const auto entries = node(value_).members();
  if (index >= entries.size()) {
    return std::nullopt;
  }
  return entries[index].key;
}

std::optional<JsonRef> JsonRef::value_at(const std::size_t index) const noexcept {
  const auto entries = node(value_).members();
  if (index >= entries.size()) {
    return std::nullopt;
  }
  return JsonRef{&entries[index].value};
}

std::optional<JsonRef> JsonRef::find(const std::string_view name) const noexcept {
  const auto* found = node(value_).find(name);
  if (found == nullptr) {
    return std::nullopt;
  }
  return JsonRef{found};
}

std::optional<JsonRef> JsonRef::at_pointer(std::string_view pointer) const {
  const Value* current = &node(value_);
  std::string storage;
  while (!pointer.empty()) {
    if (pointer.front() != '/') {
      return std::nullopt;
    }
    pointer.remove_prefix(1);
    const auto token = pointer.substr(0, pointer.find('/'));
    pointer.remove_prefix(token.size());
    if (current->kind() == JsonKind::array) {
      const auto index = pointer_index(token);
      const auto items = current->elements();
      if (!index || *index >= items.size()) {
        return std::nullopt;
      }
      current = &items[*index];
    } else {
      const auto name = pointer_key(token, storage);
      if (!name) {
        return std::nullopt;
      }
      current = current->find(*name);
      if (current == nullptr) {
        return std::nullopt;
      }
    }
  }
  return JsonRef{current};
}

std::optional<JsonView>
JsonView::own(const std::optional<JsonRef> child) const noexcept {
  if (!child) {
    return std::nullopt;
  }
  if (owner_ != nullptr) {
    detail::retain_json_document(owner_);
  }
  return JsonView{child->value_, owner_};
}

std::optional<JsonView> JsonView::at(const std::size_t index) const noexcept {
  return own(ref().at(index));
}

std::optional<std::string_view>
JsonView::key_at(const std::size_t index) const noexcept {
  return ref().key_at(index);
}

std::optional<JsonView> JsonView::value_at(const std::size_t index) const noexcept {
  return own(ref().value_at(index));
}

std::optional<JsonView> JsonView::find(const std::string_view name) const noexcept {
  return own(ref().find(name));
}

std::optional<JsonView> JsonView::at_pointer(const std::string_view pointer) const {
  return own(ref().at_pointer(pointer));
}

std::size_t JsonRef::depth() const noexcept {
  return detail::json::nesting(node(value_));
}

std::string_view JsonRef::source() const noexcept { return node(value_).source(); }

Json JsonRef::to_json() const {
  return Json{.text = detail::json::write(node(value_))};
}

void JsonRef::to_json_into(std::string& output) const {
  const Value& target = node(value_);
  if (output.empty() &&
      (target.kind() == JsonKind::array || target.kind() == JsonKind::object)) {
    output.reserve(target.source().size());
  }
  detail::json::write(target, output);
}

Json JsonRef::to_pretty_json(const std::size_t indent) const {
  return detail::pretty_json(to_json(), indent);
}

bool JsonRef::operator==(const JsonRef& other) const noexcept {
  return equivalent(node(value_), node(other.value_));
}

std::string escape_json_string(const std::string_view value) {
  return detail::json::quote(value);
}

namespace detail {

Json json_node::to_json() const { return Json{.text = json::write(*value_)}; }

} // namespace detail

} // namespace schemacpp
