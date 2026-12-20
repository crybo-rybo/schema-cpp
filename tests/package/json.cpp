#include <schemacpp/json.hpp>
#include <string_view>

static_assert(__cplusplus == 202302L, "the JSON consumer must build as C++23");

int main() {
  constexpr std::string_view input{R"({"z":0,"a":42})"};
  const auto parsed = schemacpp::JsonView::parse(input);
  if (!parsed || parsed->to_json().text != R"({"a":42,"z":0})") {
    return 1;
  }

  const auto repeated =
      schemacpp::JsonView::parse(R"({"a":1,"a":2})", {.reject_duplicate_keys = true});
  return !repeated && repeated.error().location.has_value() &&
                 repeated.error().json_error == schemacpp::JsonErrorKind::duplicate_key
             ? 0
             : 1;
}
