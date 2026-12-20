// EXPECT: schemacpp::patch_t requires an unqualified plain aggregate
#include <schemacpp/codec.hpp>

struct Row {
  int count;
};

using Update = schemacpp::patch_t<const Row&>;
