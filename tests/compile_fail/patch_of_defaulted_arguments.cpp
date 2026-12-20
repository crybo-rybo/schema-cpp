// EXPECT: scrydantic::patch_t cannot update defaulted function arguments independently
#include <scrydantic/codec.hpp>
#include <scrydantic/tools.hpp>

int sum(int first = 1, int second = 2);

using Update = scrydantic::patch_t<scrydantic::arguments_t<^^sum>>;
