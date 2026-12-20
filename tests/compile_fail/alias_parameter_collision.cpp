// EXPECT: which both map to the JSON key "count"
#include <scrydantic/scrydantic.hpp>

[[= scrydantic::tool{"Add two values"}]] int
    add([[= scrydantic::alias{"count"}]] int left, int count) {
  return left + count;
}

const auto tools = scrydantic::bind<^^add>();
