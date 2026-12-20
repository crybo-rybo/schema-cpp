// EXPECT: schemacpp::patch_t cannot update defaulted function arguments independently
#include <schemacpp/codec.hpp>
#include <schemacpp/tools.hpp>

int sum(int first = 1, int second = 2);

using Update = schemacpp::patch_t<schemacpp::arguments_t<^^sum>>;
