// EXPECT: int is not a plain aggregate, so it has no JSON object keys
#include <schemacpp/codec.hpp>

void visit_integer() {
  schemacpp::for_each_field(42, [](const auto&, const auto&) {});
}
