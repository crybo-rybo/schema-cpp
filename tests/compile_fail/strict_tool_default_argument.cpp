// EXPECT: tools::search has no strict schema: tools::search parameter `limit`: int has
// a default argument, and a strict schema has the model supply every argument
#include <schemacpp/tools.hpp>
#include <string>

// A default argument's value is not visible to reflection, so the schema could not
// tell the model what it was leaving out.
namespace tools {
[[= schemacpp::tool{"Search the index"}]] std::string search(std::string query,
                                                             int limit = 10);
}

auto bind_tools() { return schemacpp::bind<^^tools, schemacpp::SchemaMode::strict>(); }
