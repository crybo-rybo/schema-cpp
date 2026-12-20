// EXPECT: scrydantic::literal requires UTF-8 text
#include <scrydantic/codec.hpp>

using Invalid = scrydantic::literal<"\xff">;
static_assert(!scrydantic::schema_v<Invalid>.empty());
