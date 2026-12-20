// EXPECT: scrydantic::patch_t cannot update another patch
#include <scrydantic/codec.hpp>

struct Row {
  int count;
};

using Update = scrydantic::patch_t<scrydantic::patch_t<Row>>;
