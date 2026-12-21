#include <schemacpp/json.hpp>
#include <string_view>

static_assert(__cplusplus == 202302L, "the JSON consumer must build as C++23");
static_assert(noexcept(schemacpp::is_valid_utf8(std::string_view{})));
static_assert(schemacpp::is_valid_utf8("caf\xC3\xA9"));
static_assert(schemacpp::is_valid_utf8(std::string_view{"a\0\"b\n", 5}));
static_assert(!schemacpp::is_valid_utf8("\xC3"));

int main() {
  constexpr std::string_view input{R"({"z":0,"a":42})"};
  if (!schemacpp::is_valid_utf8(input) || schemacpp::is_valid_utf8("\xED\xA0\x80")) {
    return 1;
  }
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
