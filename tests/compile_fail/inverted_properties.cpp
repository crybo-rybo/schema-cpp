// EXPECT: carries a scrydantic::properties whose min, 3, exceeds its max, 2
#include <map>
#include <scrydantic/codec.hpp>
#include <string>

struct Model {
  [[= scrydantic::properties{.min = 3, .max = 2}]] std::map<std::string, int> values;
};
static_assert(!scrydantic::schema_v<Model>.empty());
