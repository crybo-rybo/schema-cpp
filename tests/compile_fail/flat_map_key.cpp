// EXPECT: has a key type other than std::string
#include <flat_map>
#include <scrydantic/codec.hpp>

static_assert(!scrydantic::schema_v<std::flat_map<int, int>>.empty());
