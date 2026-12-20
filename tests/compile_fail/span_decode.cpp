// EXPECT: is an encode-only borrowed span
#include <scrydantic/codec.hpp>
#include <span>

auto read_span() { return scrydantic::decode<std::span<const int>>("[1]"); }
