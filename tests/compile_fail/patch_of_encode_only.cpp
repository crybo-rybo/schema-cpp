// EXPECT: Borrowed does not satisfy scrydantic::SupportedValue: Borrowed::text
#include <scrydantic/codec.hpp>
#include <string_view>

struct Borrowed {
  std::string_view text;
};

using Update = scrydantic::patch_t<Borrowed>;
