#pragma once

#include <algorithm>
#include <cstddef>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <vector>

// The canonical spelling of a schema, but with "properties" in the order the text has
// them, which is the order of declaration. A generated schema is equal to it: no
// whitespace, canonical numbers and strings, and sorted keys everywhere else.
[[nodiscard]] inline std::string canonical_schema(const schemacpp::JsonView& schema,
                                                  const bool is_properties = false) {
  if (!schema.is_array() && !schema.is_object()) {
    return schema.to_json().text;
  }
  struct Member {
    std::string key;
    schemacpp::JsonView value;
  };
  std::vector<Member> members;
  for (std::size_t i = 0; i < schema.size(); ++i) {
    members.push_back(schema.is_array()
                          ? Member{.key = {}, .value = schema.at(i).value()}
                          : Member{.key = std::string{schema.key_at(i).value()},
                                   .value = schema.value_at(i).value()});
  }
  if (is_properties) {
    std::ranges::sort(
        members, {}, [](const Member& member) { return member.value.source().data(); });
  }
  std::string text;
  for (const auto& [key, value] : members) {
    text += text.empty() ? "" : ",";
    if (schema.is_object()) {
      text += schemacpp::escape_json_string(key) + ':';
    }
    text += canonical_schema(value, !is_properties && key == "properties");
  }
  return schema.is_array() ? '[' + text + ']' : '{' + text + '}';
}
