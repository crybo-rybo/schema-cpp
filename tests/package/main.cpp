// Consume the reflected target through public headers. Exercise the guide's
// migration example and check that the version macros match CMake.

#include <schemacpp/schemacpp.hpp>
#include <string_view>

static_assert(std::string_view{SCHEMACPP_VERSION_STRING} == SCHEMACPP_EXPECTED_VERSION);

namespace tools {
[[= schemacpp::tool{"Add two integers"}]] int add(int a, int b) { return a + b; }
} // namespace tools

struct Batch {
  [[= schemacpp::range{.min = 1}]] int count{};
};

// The guide's pointer to the reusable apply_patch overload.
using Apply = schemacpp::Status (*)(Batch&, const schemacpp::patch_t<Batch>&);
constexpr Apply apply = &schemacpp::apply_patch<Batch>;

int main() {
  const auto trusted = schemacpp::decode<Batch>("{}");
  const auto checked = schemacpp::decode<Batch>("{}", {.validate_defaults = true});
  if (!trusted || trusted->count != 0 || checked ||
      checked.error().issues.size() != 1 ||
      !checked.error().issues.front().from_default) {
    return 1;
  }
  Batch batch{.count = 1};
  schemacpp::patch_t<Batch> changes{};
  changes.count = 2;
  if (!apply(batch, changes) || batch.count != 2) {
    return 1;
  }
  auto bound = schemacpp::bind<^^tools>();
  auto result = bound.front().invoke(schemacpp::Json{.text = R"({"a":2,"b":3})"});
  return result && result->text == "5" ? 0 : 1;
}
