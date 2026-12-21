#include "json/core.hpp" // IWYU pragma: keep

#include "json/document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <schemacpp/error.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace schemacpp {
namespace {

// ASCII identifier check for RFC 9535 dot shorthand (others are bracket-quoted).
[[nodiscard]] bool is_identifier(const std::string_view key) noexcept {
  const auto starts_word = [](const char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || character == '_';
  };
  const auto continues_word = [&starts_word](const char character) {
    return starts_word(character) || (character >= '0' && character <= '9');
  };
  return !key.empty() && starts_word(key.front()) &&
         std::ranges::all_of(key, continues_word);
}

void append_index(std::string& text, const std::size_t index) {
  std::array<char, 24> buffer;
  const auto written =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), index);
  text.append(buffer.data(), written.ptr);
}

struct segment_writer {
  std::string& text;

  void operator()(const std::string& key) const {
    if (is_identifier(key)) {
      text.push_back('.');
      text.append(key);
      return;
    }
    text.push_back('[');
    detail::json::append_quoted(text, key);
    text.push_back(']');
  }

  void operator()(const std::size_t index) const {
    text.push_back('[');
    append_index(text, index);
    text.push_back(']');
  }
};

// True if `name` contains only [A-Za-z0-9_.-] and can appear unquoted in a list.
[[nodiscard]] bool is_plain_tool_name(const std::string_view name) noexcept {
  constexpr auto is_plain = [](const char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_' ||
           character == '-' || character == '.';
  };
  return !name.empty() && std::ranges::all_of(name, is_plain);
}

} // namespace

std::string json_path(const std::span<const PathSegment> path) {
  std::string text{"$"};
  for (const auto& segment : path) {
    std::visit(segment_writer{.text = text}, segment);
  }
  return text;
}

std::string json_pointer(const std::span<const PathSegment> path) {
  std::string text{};
  for (const auto& segment : path) {
    text.push_back('/');
    if (const auto* index = std::get_if<std::size_t>(&segment)) {
      append_index(text, *index);
      continue;
    }
    for (const char byte : std::get<std::string>(segment)) {
      if (byte == '~') {
        text.append("~0");
      } else if (byte == '/') {
        text.append("~1");
      } else {
        text.push_back(byte);
      }
    }
  }
  return text;
}

Error unknown_tool_error(const std::string_view name,
                         const std::span<const std::string_view> known) {
  std::string message{"unknown tool "};
  detail::json::append_quoted(message, name);
  if (known.empty()) {
    message += "; there are no tools";
  }
  std::string_view separator = "; known tools: ";
  for (const auto known_name : known) {
    message += separator;
    if (is_plain_tool_name(known_name)) {
      message += known_name;
    } else {
      detail::json::append_quoted(message, known_name);
    }
    separator = ", ";
  }
  auto error = tool_error(std::move(message));
  error.stage = ErrorStage::unknown_tool;
  return error;
}

} // namespace schemacpp
