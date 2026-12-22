// EXPECT: Search has no strict schema: Search::filters[]:
// std::map<std::__cxx11::basic_string<char>, int> is a map, and a strict schema names
// every key; use a std::vector of a struct
#include <map>
#include <schemacpp/codec.hpp>
#include <string>
#include <string_view>
#include <vector>

// Strict modes require additionalProperties to be false, so a map has no schema
// there. SchemaMode::standard still describes one.
struct Search {
  std::vector<std::map<std::string, int>> filters;
};

constexpr std::string_view schema =
    schemacpp::schema_v<Search, schemacpp::SchemaMode::strict>;
