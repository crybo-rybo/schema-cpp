// EXPECT: scrydantic::patch_t requires an unqualified plain aggregate
#include <scrydantic/codec.hpp>

struct Row {
  int count;
};

using Update = scrydantic::patch_t<const Row&>;
