// EXPECT: schemacpp::patch_t cannot update another patch
#include <schemacpp/codec.hpp>

struct Row {
  int count;
};

using Update = schemacpp::patch_t<schemacpp::patch_t<Row>>;
