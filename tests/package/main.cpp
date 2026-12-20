// Consume the reflected target through public headers. Exercise the guide's
// migration example and check that the version macros match CMake.

#include <scrydantic/scrydantic.hpp>
#include <string_view>

static_assert(std::string_view{SCRYDANTIC_VERSION_STRING} ==
              SCRYDANTIC_EXPECTED_VERSION);

namespace tools {
[[= scrydantic::tool{"Add two integers"}]] int add(int a, int b) { return a + b; }
} // namespace tools

struct Batch {
  [[= scrydantic::range{.min = 1}]] int count{};
};

// The migration guide's pointer to the reusable apply_patch overload.
using Apply = scrydantic::Status (*)(Batch&, const scrydantic::patch_t<Batch>&);
constexpr Apply apply = &scrydantic::apply_patch<Batch>;

int main() {
  const auto trusted = scrydantic::decode<Batch>("{}");
  const auto checked = scrydantic::decode<Batch>("{}", {.validate_defaults = true});
  if (!trusted || trusted->count != 0 || checked ||
      checked.error().issues.size() != 1 ||
      !checked.error().issues.front().from_default) {
    return 1;
  }
  Batch batch{.count = 1};
  scrydantic::patch_t<Batch> changes{};
  changes.count = 2;
  if (!apply(batch, changes) || batch.count != 2) {
    return 1;
  }
  auto bound = scrydantic::bind<^^tools>();
  auto result = bound.front().invoke(scrydantic::Json{.text = R"({"a":2,"b":3})"});
  return result && result->text == "5" ? 0 : 1;
}
