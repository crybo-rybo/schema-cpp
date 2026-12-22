// EXPECT: clocks::format has parameter `with_date`: is the second with a default
// argument, and a call cannot give it without the first; take a struct whose members
#include <cstdint>
#include <schemacpp/tools.hpp>
#include <string>

// A schema has no plain way to say that `with_date` needs `zone`.
namespace clocks {
[[= schemacpp::tool{"Format a time"}]] std::string
    format(std::int64_t seconds, std::string zone = "UTC", bool with_date = false);
}

auto bind_tools() { return schemacpp::bind<^^clocks>(); }
