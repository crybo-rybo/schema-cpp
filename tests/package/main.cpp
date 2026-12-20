// Consume the reflected target through public headers. Exercise the guide's
// migration example and check that the version macros match CMake.

#include <schemacpp/schemacpp.hpp>
#include <string_view>

static_assert(std::string_view{SCHEMACPP_VERSION_STRING} == SCHEMACPP_EXPECTED_VERSION);

namespace tools {
[[= schemacpp::tool{"Add two integers"}]] int add(int a, int b) { return a + b; }
inline int defaulted(int a, int b = 1) { return a + b; }
} // namespace tools

struct Batch {
  [[= schemacpp::range{.min = 1}]] int count{};
};

struct Borrowed {
  std::string_view text{};
};

struct FlattenedValid {
  [[= schemacpp::flatten]] Batch batch{};
};

struct FlattenedPatch {
  [[= schemacpp::flatten]] schemacpp::patch_t<Batch> changes{};
};

struct FlattenedQualified {
  [[= schemacpp::flatten]] const Batch batch{};
};

struct FlattenedDefaulted {
  [[= schemacpp::flatten]] schemacpp::arguments_t<^^tools::defaulted> args{};
};

static_assert(schemacpp::patch_diagnostic<Batch>().empty());
static_assert(schemacpp::patch_diagnostic<FlattenedValid>().empty());
static_assert(!schemacpp::patch_diagnostic<int>().empty());
static_assert(!schemacpp::patch_diagnostic<const Batch>().empty());
static_assert(!schemacpp::patch_diagnostic<schemacpp::patch_t<Batch>>().empty());
static_assert(
    !schemacpp::patch_diagnostic<schemacpp::arguments_t<^^tools::defaulted>>().empty());
static_assert(!schemacpp::patch_diagnostic<Borrowed>().empty());
static_assert(!schemacpp::patch_diagnostic<FlattenedPatch>().empty());
static_assert(!schemacpp::patch_diagnostic<FlattenedQualified>().empty());
static_assert(!schemacpp::patch_diagnostic<FlattenedDefaulted>().empty());

// The guide's pointer to the reusable apply_patch overload.
using Apply = schemacpp::Status (*)(Batch&, const schemacpp::patch_t<Batch>&);
constexpr Apply apply = &schemacpp::apply_patch<Batch>;

bool check_errors(const schemacpp::Error& first) {
  const auto second = schemacpp::decode<Batch>("{}", {.validate_defaults = true});
  if (second || first != second.error()) {
    return false;
  }
  constexpr std::string_view refused_reason{"rejected"};
  const auto refused = schemacpp::fail(refused_reason);
  return schemacpp::to_string(first.issues.front().kind) == "violated_constraint" &&
         refused.error() == schemacpp::rejection("rejected");
}

int main() {
  const auto trusted = schemacpp::decode<Batch>("{}");
  const auto checked = schemacpp::decode<Batch>("{}", {.validate_defaults = true});
  if (!trusted || trusted->count != 0 || checked ||
      checked.error().issues.size() != 1 ||
      !checked.error().issues.front().from_default || !check_errors(checked.error())) {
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
