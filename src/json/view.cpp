#include "json/core.hpp" // IWYU pragma: keep

#include "json/document.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <scrydantic/detail/json_text.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace scrydantic {
namespace {

// JsonView type-erases detail::json::Value* via an aliasing shared_ptr<const void>
// owning the Document so the public header stays free of internal document types.
[[nodiscard]] const detail::json::Value* node(const void* value) noexcept {
  return static_cast<const detail::json::Value*>(value);
}

} // namespace

JsonView::JsonView(std::shared_ptr<const void> value) noexcept
    : value_(std::move(value)) {}

std::expected<JsonView, detail::json_parse_error>
detail::json_node::parse(const std::string_view text) {
  auto document = detail::json::parse(text);
  if (!document) {
    return std::unexpected(detail::json::describe(text, document.error()));
  }
  auto owner = std::make_shared<const detail::json::Document>(std::move(*document));
  const detail::json::Value* const root = owner.get();
  return JsonView{std::shared_ptr<const void>{std::move(owner), root}};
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
                 .location = error.location};
  });
}

Result<JsonView> JsonView::parse(const Json& json, const JsonParseOptions options) {
  return parse(std::string_view{json.text}, options);
}

JsonKind JsonView::kind() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? JsonKind::null : value->kind();
}

std::optional<bool> JsonView::boolean() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->boolean();
}

std::optional<std::int64_t> JsonView::integer() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->integer();
}

std::optional<std::int64_t> JsonView::signed_integer() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->signed_integer();
}

std::optional<std::uint64_t> JsonView::unsigned_integer() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->unsigned_integer();
}

std::optional<double> JsonView::number() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->number();
}

std::optional<std::string_view> JsonView::string() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::nullopt : value->string();
}

std::size_t JsonView::size() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? 0 : value->size();
}

std::optional<JsonView> JsonView::at(const std::size_t index) const noexcept {
  const auto* value = node(value_.get());
  const auto elements = value == nullptr ? detail::json::Array{} : value->elements();
  if (index >= elements.size()) {
    return std::nullopt;
  }
  return JsonView{std::shared_ptr<const void>{value_, &elements[index]}};
}

std::optional<std::string_view>
JsonView::key_at(const std::size_t index) const noexcept {
  const auto* value = node(value_.get());
  const auto members = value == nullptr ? detail::json::Object{} : value->members();
  if (index >= members.size()) {
    return std::nullopt;
  }
  return members[index].key;
}

std::optional<JsonView> JsonView::value_at(const std::size_t index) const noexcept {
  const auto* value = node(value_.get());
  const auto members = value == nullptr ? detail::json::Object{} : value->members();
  if (index >= members.size()) {
    return std::nullopt;
  }
  return JsonView{std::shared_ptr<const void>{value_, &members[index].value}};
}

std::optional<JsonView> JsonView::find(const std::string_view name) const noexcept {
  const auto* value = node(value_.get());
  const auto* found = value == nullptr ? nullptr : value->find(name);
  if (found == nullptr) {
    return std::nullopt;
  }
  return JsonView{std::shared_ptr<const void>{value_, found}};
}

std::size_t JsonView::depth() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? 0 : detail::json::nesting(*value);
}

std::string_view JsonView::source() const noexcept {
  const auto* value = node(value_.get());
  return value == nullptr ? std::string_view{"null"} : value->source();
}

Json JsonView::to_json() const {
  const auto* value = node(value_.get());
  if (value == nullptr) {
    return Json{.text = "null"};
  }
  return Json{.text = detail::json::write(*value)};
}

std::string escape_json_string(const std::string_view value) {
  return detail::json::quote(value);
}

namespace detail {
namespace {

// Backing value for a default-constructed JsonView.
const json::Value null_value{};

} // namespace

json_node::json_node(const JsonView& view) noexcept
    : value_{view.value_ ? node(view.value_.get()) : &null_value} {}

Json json_node::to_json() const { return Json{.text = json::write(*value_)}; }

} // namespace detail

} // namespace scrydantic
