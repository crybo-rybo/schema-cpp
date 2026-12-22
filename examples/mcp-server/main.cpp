#include "notes.hpp"
#include "server.hpp"

#include <iostream>
#include <memory>
#include <utility>

int main() {
  auto tools =
      schemacpp::ToolSet<>::make(schemacpp::bind(std::make_shared<notes::Notebook>()));
  if (!tools) {
    std::cerr << tools.error().message << '\n';
    return 1;
  }
  mcp::Server server{
      *std::move(tools),
      {.name = "notes",
       .version = "1",
       // What a client may show the model before it knows any of the tools.
       .instructions = "A notebook that is empty at the start of each session. "
                       "find_notes gives the id that read_note and delete_note take."}};
  // The answers are the only thing on standard output. The log is on standard error.
  server.serve(std::cin, std::cout);
}
