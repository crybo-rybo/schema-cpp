// EXPECT: schemacpp::literal requires UTF-8 text
#include <schemacpp/codec.hpp>

using Invalid = schemacpp::literal<"\xff">;
static_assert(!schemacpp::schema_v<Invalid>.empty());
