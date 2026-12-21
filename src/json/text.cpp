#include "json/core.hpp" // IWYU pragma: keep

#include "json/document.hpp"

#include <cstddef>
#include <functional>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace schemacpp {

bool is_valid_json(const std::string_view text) noexcept {
  return detail::json::validate(text);
}

std::string format_json_number(const double value) {
  std::string text{};
  detail::append_canonical_json_number(text, value);
  return text;
}

} // namespace schemacpp

namespace schemacpp::detail {

json_validity check_json(const std::string_view input,
                         const std::size_t depth) noexcept {
  return json::check(input, depth);
}

namespace {

// Out-of-line slow path keeps json_input's stack buffer off the canonical fast path.
[[gnu::noinline]] json_validity append_canonical_json_slow(std::string& output,
                                                           const std::string_view text,
                                                           const std::size_t depth) {
  // Unescaped strings and keys borrow text until the writer finishes.
  json_input input;
  const auto document = input.parse(text);
  if (!document) {
    return json_validity::invalid;
  }
  const std::less<const char*> less{};
  if (!less(text.data(), output.data()) &&
      less(text.data(), output.data() + output.size())) [[unlikely]] {
    std::string buffer;
    const auto validity = document->append_canonical(buffer, depth);
    output.append(buffer);
    return validity;
  }
  return document->append_canonical(output, depth);
}

} // namespace

json_validity append_canonical_json(std::string& output, const std::string_view text,
                                    const std::size_t depth) {
  if (json::is_canonical(text, depth)) [[likely]] {
    output.append(text);
    return json_validity::valid;
  }
  return append_canonical_json_slow(output, text, depth);
}

json_validity json_node::append_canonical(std::string& output,
                                          const std::size_t depth) const {
  // Only the surviving members contribute to the output depth. Duplicates
  // that were discarded can be deeper than the canonical value.
  if (depth + json::nesting(*value_) > max_json_depth) {
    return json_validity::too_deep;
  }
  json::write(*value_, output);
  return json_validity::valid;
}

bool append_utf8_json_string(std::string& output, const std::string_view text) {
  return json::append_quoted_utf8(output, text);
}

namespace {

// The input comes from one of the canonical writers. Skip quoted spans
// without interpreting escapes or changing the spelling of any token.
[[nodiscard]] std::size_t closing_quote(const std::string_view text,
                                        std::size_t index) noexcept {
  for (++index; index < text.size() && text[index] != '"'; ++index) {
    if (text[index] == '\\') {
      ++index;
    }
  }
  return index;
}

} // namespace

Json pretty_json(Json compact, const std::size_t indent) {
  const std::string_view text = compact.text;
  if (text.size() <= 2 || (text.front() != '[' && text.front() != '{')) {
    return compact;
  }
  std::string output;
  append_pretty_json(output, text, indent);
  return Json{.text = std::move(output)};
}

void append_pretty_json(std::string& output, const std::string_view text,
                        const std::size_t indent) {
  if (text.size() <= 2 || (text.front() != '[' && text.front() != '{')) {
    output.append(text);
    return;
  }
  output.reserve(output.size() + (indent == 0 ? text.size() + (text.size() / 4U)
                                              : (text.size() * 2U) + 16U));
  std::string line{"\n"};
  std::size_t first = 0;
  const auto copy_to = [&](const std::size_t end) {
    output.append(text.substr(first, end - first));
    first = end;
  };
  for (std::size_t index = 0; index < text.size(); ++index) {
    switch (text[index]) {
    case '"':
      index = closing_quote(text, index);
      break;
    case '[':
    case '{':
      if (text[index + 1] == ']' || text[index + 1] == '}') {
        ++index;
        break;
      }
      copy_to(index + 1);
      line.append(indent, ' ');
      output.append(line);
      break;
    case ']':
    case '}':
      copy_to(index);
      line.resize(line.size() - indent);
      output.append(line);
      break;
    case ',':
      copy_to(index + 1);
      output.append(line);
      break;
    case ':':
      copy_to(index + 1);
      output.push_back(' ');
      break;
    default:
      break;
    }
  }
  copy_to(text.size());
}

} // namespace schemacpp::detail
