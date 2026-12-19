// EXPECT: Palette is not an enum, so it has no enumerator names
#include <scrydantic/codec.hpp>

// enumerator_name() names an enum's enumerators. A non-enum value has no
// enumerator name.
enum class Color { red, green };

struct Palette {
  Color accent{};
};

static_assert(scrydantic::enumerator_name(Palette{}).empty());
