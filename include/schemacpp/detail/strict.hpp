#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <meta>
#include <schemacpp/annotations.hpp>
#include <schemacpp/detail/constraints.hpp>
#include <schemacpp/detail/json_string.hpp>
#include <schemacpp/detail/meta.hpp>
#include <schemacpp/detail/model.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The form that the strict modes of both Claude and OpenAI accept: what it refuses,
// and how it says in a description what it has no keyword for. The providers' rules
// were read on 2026-12-22; docs/guide.md, "Strict schemas", lists them.
namespace schemacpp::detail {

template <typename Binding> struct synthesized_arguments;

// The function whose parameters make up `type`, or null.
consteval std::meta::info arguments_function(const std::meta::info type) {
  const auto scope = std::meta::parent_of(type);
  if (!is_specialization_of(scope, ^^synthesized_arguments)) {
    return {};
  }
  const auto binding = std::meta::template_arguments_of(scope).front();
  return std::meta::extract<std::meta::info>(
      std::meta::template_arguments_of(binding).front());
}

// Walks a type that already satisfies SupportedValue, and returns the first part that
// a strict schema cannot describe, or an empty string.
class strict_checker {
public:
  consteval std::string check_root(const std::meta::info type) {
    if (auto text = check(type, {}); !text.empty()) {
      return text;
    }
    if (kind_of(unwrap_transparent(type, true)) == value_kind::aggregate) {
      return {};
    }
    return value_checker::problem({}, type,
                                  "is not a JSON object, which the root of a strict "
                                  "schema must be; make it a member of a struct");
  }

private:
  // The objects around the one being read.
  std::vector<std::meta::info> open_{};

  consteval std::string check(const std::meta::info reflected,
                              const std::string& path) {
    const auto type = unwrap_transparent(reflected, true);
    switch (kind_of(type)) {
    case value_kind::optional:
      return check(element_of(type), path);
    case value_kind::sequence:
      return check(element_of(type), value_checker::element_path(path, type));
    case value_kind::variant:
      return check_alternatives(type, path);
    case value_kind::aggregate:
      return check_object(type, path);
    case value_kind::map:
      return value_checker::problem(
          path, type,
          "is a map, and a strict schema names every key; use a std::vector of a "
          "struct that has a key and a value member");
    case value_kind::tuple:
      return value_checker::problem(
          path, type,
          "gives each position of an array its own type, which a strict schema "
          "cannot; use a struct, or a std::array if every item has one type");
    case value_kind::json:
    case value_kind::json_object:
    case value_kind::json_array:
      return value_checker::problem(
          path, type,
          "holds JSON of any shape, and a strict schema describes every value; use a "
          "type that describes it, or a std::string of JSON text");
    default:
      return {};
    }
  }

  consteval std::string check_alternatives(const std::meta::info type,
                                           const std::string& path) {
    for (const auto alternative : alternatives_of(type)) {
      if (alternative_kind_of(alternative) == alternative_kind::null) {
        continue;
      }
      if (auto text =
              check(alternative, value_checker::alternative_path(path, alternative));
          !text.empty()) {
        return text;
      }
    }
    return {};
  }

  consteval std::string check_object(const std::meta::info type,
                                     const std::string& path) {
    if (patch_model_of(type) != std::meta::info{}) {
      return value_checker::problem(
          path, type,
          "leaves out the members it does not change, and a strict schema requires "
          "every member; use a struct whose members are std::optional");
    }
    if (std::ranges::contains(open_, type)) {
      return value_checker::problem(
          path, type,
          "contains itself, and a strict schema cannot be recursive; use a flat "
          "std::vector whose items each name their parent");
    }
    open_.push_back(type);
    if (open_.size() > 10) {
      return value_checker::problem(
          path, type,
          "is nested in 10 other objects, and a strict schema nests at most 10 in "
          "all; flatten some of them");
    }
    const auto function = arguments_function(type);
    for (const auto& field : declared_fields_of(type, true)) {
      const auto here = function == std::meta::info{}
                            ? value_checker::field_path(path, type, field)
                            : entity_name(function) + " parameter `" +
                                  owned_text(std::meta::identifier_of(field.member)) +
                                  "`";
      if (auto text = check_field(field.member, here); !text.empty()) {
        return text;
      }
    }
    open_.pop_back();
    return {};
  }

  consteval std::string check_field(const std::meta::info member,
                                    const std::string& path) {
    if (is_extra(member)) {
      return at_path(path, "carries schemacpp::extra, and a strict schema names every "
                           "member; use a std::vector of a struct that has a key and a "
                           "value member");
    }
    const auto type = value_type_of(member);
    if (is_defaulted_argument(member)) {
      return value_checker::problem(
          path, type,
          "has a default argument, and a strict schema has the model supply every "
          "argument and cannot tell it the default; take a struct whose member has "
          "the initializer, or a std::optional parameter without a default");
    }
    return check(type, path);
  }
};

template <typename Type> consteval std::string_view strict_schema_diagnostic() {
  const auto problem = strict_checker{}.check_root(^^Type);
  if (problem.empty()) {
    return {};
  }
  const auto type = plain_type(^^Type);
  const auto function =
      std::meta::is_class_type(type) ? arguments_function(type) : std::meta::info{};
  return static_string(
      (function == std::meta::info{} ? display(^^Type) : entity_name(function)) +
      " has no strict schema: " + problem);
}

// The formats that both providers list.
inline constexpr std::array<std::string_view, 9> strict_formats{
    "date", "date-time", "duration", "email", "hostname",
    "ipv4", "ipv6",      "time",     "uuid",
};

// The length of the `{n}`, `{n,}` or `{n,m}` that `text` starts with, or 0. No size is
// documented for "simple" ones, so counts under 100 are a cautious guess.
consteval std::size_t simple_repeat(const std::string_view text) {
  std::size_t at = 1;
  const auto digits = [&] {
    const auto first = at;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
      ++at;
    }
    return at - first;
  };
  if (const auto least = digits(); least == 0 || least > 2) {
    return 0;
  }
  if (at < text.size() && text[at] == ',') {
    ++at;
    if (digits() > 2) {
      return 0;
    }
  }
  return at < text.size() && text[at] == '}' ? at + 1 : 0;
}

// The length of the escape that `text` starts with, or 0 if Claude does not document
// it. The text is that of a JSON literal, which writes a backslash as two.
consteval std::size_t simple_escape(const std::string_view text) {
  if (text.starts_with(R"(\")")) {
    return 2;
  }
  if (!text.starts_with(R"(\\)") || text.size() == 2) {
    return 0;
  }
  if (text.substr(2).starts_with(R"(\\)")) {
    return 4;
  }
  return std::string_view{R"(dws^$.*+?()[]{}|/-)"}.contains(text[2]) ? 3 : 0;
}

// The length of the class that `text` starts with, such as `[^a-z*]`, or 0. Quantifiers
// mean nothing in one. Engines disagree about an empty class and about a `[` inside.
consteval std::size_t simple_class(const std::string_view text) {
  const std::size_t first = text.starts_with("[^") ? 2 : 1;
  for (auto at = first; at < text.size();) {
    if (text[at] == ']') {
      return at == first ? 0 : at + 1;
    }
    const auto length = text[at] == '['    ? 0
                        : text[at] == '\\' ? simple_escape(text.substr(at))
                                           : 1;
    if (length == 0) {
      return 0;
    }
    at += length;
  }
  return 0;
}

// Whether a pattern keeps to what Claude documents: classes, groups, `*`, `+`, `?` and
// a simple `{n,m}`. Others may be an error, so they go into the description.
consteval bool is_strict_pattern(const std::string_view text) {
  // After a quantifier or a parenthesis, `?` starts an extension.
  bool closed = false;
  for (std::size_t at = 0; at < text.size();) {
    const auto rest = text.substr(at);
    const bool quantifier = std::string_view{"*+?{"}.contains(rest.front());
    if (rest.front() == '|' || (quantifier && closed)) {
      return false;
    }
    closed = quantifier || rest.front() == '(';
    const auto length = rest.front() == '{'    ? simple_repeat(rest)
                        : rest.front() == '['  ? simple_class(rest)
                        : rest.front() == '\\' ? simple_escape(rest)
                                               : 1;
    if (length == 0) {
      return false;
    }
    at += length;
  }
  return true;
}

using schema_keywords = std::vector<schema_keyword>;

// What a JSON string literal holds, still escaped.
consteval std::string literal_text(const std::string& literal) {
  return literal.substr(1, literal.size() - 2);
}

// Adds a sentence, already escaped for a JSON string, to the end of a description.
consteval void describe(schema_keywords& keywords, std::string sentence) {
  auto found = std::ranges::find(keywords, std::string_view{"description"},
                                 &schema_keyword::key);
  if (found == keywords.end()) {
    found = keywords.insert(found, {.key = "description", .value = R"("")"});
  }
  auto& text = found->value;
  text.pop_back();
  if (text.size() > 1) {
    text += std::string_view{".!?"}.contains(text.back()) ? " " : ". ";
  }
  if (sentence.front() >= 'a' && sentence.front() <= 'z') {
    sentence.front() = static_cast<char>(sentence.front() - 'a' + 'A');
  }
  text += sentence + ".\"";
}

// `value` is a JSON literal. A string is shown as its own text between quotation
// marks, so a pattern reads as it was written.
consteval std::string described_value(const std::string& value) {
  if (value.starts_with('"')) {
    return R"(\")" + literal_text(value) + R"(\")";
  }
  std::string text{};
  append_json_string(text, value);
  return literal_text(text);
}

consteval bool is_strict_keyword(const std::string_view key, const std::string& value,
                                 const bool is_string) {
  if (key == "format") { // Allowed on any member, and documented for strings.
    return is_string && std::ranges::contains(strict_formats, literal_text(value));
  }
  if (key == "pattern") {
    return is_strict_pattern(literal_text(value));
  }
  if (key == "minItems") {
    return value == "0" || value == "1";
  }
  return std::ranges::contains(
      std::array<std::string_view, 11>{"additionalProperties", "anyOf", "description",
                                       "enum", "items", "maxLength", "minLength",
                                       "properties", "required", "title", "type"},
      key);
}

// Keeps the keywords that both providers accept, and says the others in the
// description: a rule in the words that decoding refuses a value with, and anything
// else as its name and value.
consteval schema_keywords strict_keywords(schema_keywords keywords) {
  schema_keywords kept{};
  schema_keywords described{};
  std::string fallback{};
  const bool is_string =
      std::ranges::any_of(keywords, [](const schema_keyword& keyword) {
        return keyword.key == "type" && keyword.value == R"("string")";
      });
  for (auto& [key, value] : keywords) {
    if (key == "const") {
      kept.push_back({.key = "enum", .value = "[" + value + "]"});
    } else if (key == "default") {
      fallback = std::move(value);
    } else if (!is_strict_keyword(key, value, is_string)) {
      if (key == "minItems") {
        kept.push_back({.key = "minItems", .value = "1"});
      }
      described.push_back({.key = std::move(key), .value = std::move(value)});
    } else {
      // Claude accepts these two without enforcing them.
      if (key == "minLength" || key == "maxLength") {
        described.push_back({.key = key, .value = value});
      }
      kept.push_back({.key = std::move(key), .value = std::move(value)});
    }
  }
  for (const auto& [key, value] : described) {
    const auto rule = keyword_rule(key, value);
    if (rule.empty()) {
      std::string name{};
      append_json_string(name, key);
      describe(kept, literal_text(name) + ": " + described_value(value));
    } else {
      describe(kept, rule);
    }
  }
  // Every member is required, so a default is only the value to fall back on.
  if (!fallback.empty()) {
    describe(kept, "default: " + described_value(fallback));
  }
  return kept;
}

} // namespace schemacpp::detail
