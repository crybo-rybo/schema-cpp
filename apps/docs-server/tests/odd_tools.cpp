// The server with tools that a folder of documents does not have: one that throws, one
// whose result cannot be written, and results of other kinds. server_test.py runs it.

#include "server.hpp"
#include "tools.hpp"

#include <iostream>
#include <limits>
#include <schemacpp/schemacpp.hpp>
#include <stdexcept>
#include <utility>

namespace odd {

using namespace schemacpp::annotations;

// clang-format off

[[= schemacpp::tool{"Throws"}]]
int throws() { throw std::runtime_error{"a secret detail"}; }

[[= schemacpp::tool{"Returns a number that JSON cannot hold"}]]
double not_a_number() { return std::numeric_limits<double>::quiet_NaN(); }

[[= schemacpp::tool{"Returns a scalar"}, = title{"The answer"}]]
int scalar() { return 42; }

[[= schemacpp::tool{"Returns JSON on several lines"}]]
schemacpp::Json lines() { return {"{\n  \"b\": 1,\n  \"a\": [2]\n}"}; }

[[= schemacpp::tool{"Returns JSON as deep as JSON can be here"}]]
schemacpp::Json deep() {
  constexpr auto depth = schemacpp::max_json_depth;
  return {std::string(depth, '[') + std::string(depth, ']')};
}

[[= schemacpp::tool{"Returns a megabyte"}]]
std::string large() { return std::string(1'000'000, 'x'); }

[[= schemacpp::tool{"Returns nothing"}]]
void nothing() {}

// clang-format on

} // namespace odd

// A model provider in strict mode takes the tools of the real server too.
constexpr auto strict_tools =
    schemacpp::describe<docs::Tools, schemacpp::SchemaMode::strict>();
static_assert(strict_tools.size() == 4);

int main() {
  auto tools = schemacpp::ToolSet<>::make(schemacpp::bind<^^odd>());
  mcp::Server{*std::move(tools), {.name = "odd-tools", .version = "1"}}.serve(
      std::cin, std::cout);
}
