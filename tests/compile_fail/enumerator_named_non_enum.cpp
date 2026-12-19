// EXPECT: Palette is not an enum, so it has no enumerator names
#include <scrydantic/codec.hpp>

// enumerator_named() looks up an enum's enumerators by JSON name. A non-enum
// type has no enumerators to look up.
enum class Color { red, green };

struct Palette {
  Color accent{};
};

static_assert(!scrydantic::enumerator_named<Palette>("red").has_value());
