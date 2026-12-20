// EXPECT: int is not a plain aggregate, so it has no JSON object keys
#include <scrydantic/codec.hpp>

void visit_integer() {
  scrydantic::for_each_field(42, [](const auto&, const auto&) {});
}
