// EXPECT: schemacpp::literal requires a string, integer or bool
#include <schemacpp/codec.hpp>

using Invalid = schemacpp::literal<1.5>;
static_assert(!schemacpp::schema_v<Invalid>.empty());
