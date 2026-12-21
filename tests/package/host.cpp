#include <optional>
#include <schemacpp/bound_tool.hpp>

#ifdef __cpp_impl_reflection
#error "The host consumer must build without reflection"
#endif

int main() {
  std::optional<schemacpp::JsonView> saved;
  schemacpp::BoundTool<> tool{
      .invoke =
          [&](const schemacpp::JsonView& args) -> schemacpp::Result<schemacpp::Json> {
        saved = args;
        return schemacpp::Json{"null"};
      }};
  const schemacpp::Json invalid{"{"};
  if (tool.invoke(invalid) || saved) {
    return 1;
  }
  {
    const auto list = schemacpp::JsonView::parse(R"([{"id":1}])");
    if (!list) {
      return 2;
    }
    const auto elements = list->elements();
    if (!tool.invoke(*elements.begin())) {
      return 2;
    }
  }
  // A custom view handler may keep the arguments after the source expires.
  return saved && saved->source() == R"({"id":1})" ? 0 : 3;
}
