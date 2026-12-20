// EXPECT: [1]: char is a character type
#include <scrydantic/codec.hpp>
#include <tuple>

using Wrong = std::tuple<int, char>;
static_assert(!scrydantic::schema_v<Wrong>.empty());
