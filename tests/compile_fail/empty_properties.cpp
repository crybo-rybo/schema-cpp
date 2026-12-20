// EXPECT: carries a scrydantic::properties that sets no bound
#include <map>
#include <scrydantic/codec.hpp>
#include <string>

struct Model {
  [[= scrydantic::properties{}]] std::map<std::string, int> values;
};
static_assert(!scrydantic::schema_v<Model>.empty());
