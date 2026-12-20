// EXPECT: scrydantic::literal requires a string, integer or bool
#include <scrydantic/codec.hpp>

using Invalid = scrydantic::literal<1.5>;
static_assert(!scrydantic::schema_v<Invalid>.empty());
