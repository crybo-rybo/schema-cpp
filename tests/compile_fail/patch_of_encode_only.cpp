// EXPECT: Borrowed does not satisfy schemacpp::SupportedValue: Borrowed::text
#include <schemacpp/codec.hpp>
#include <string_view>

struct Borrowed {
  std::string_view text;
};

using Update = schemacpp::patch_t<Borrowed>;
