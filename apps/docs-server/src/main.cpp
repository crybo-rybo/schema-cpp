#include "documents.hpp"
#include "server.hpp"
#include "tools.hpp"

#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

int main(const int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <folder> [<name to leave out>...]\n"
              << "Serves the Markdown files below a folder to an MCP client.\n";
    return 2;
  }
  auto folder = docs::Folder::open(argv[1], {argv + 2, argv + argc});
  if (!folder) {
    std::cerr << folder.error().message << '\n';
    return 1;
  }
  // What a client may show the model before it knows any of the tools.
  std::string instructions =
      "The Markdown documentation in the folder \"" + folder->name() +
      "\". Use it to find and read one section of a document without loading the whole "
      "file: search_documents or outline_document names the section, and read_document "
      "reads it.";
  auto tools = schemacpp::ToolSet<>::make(
      schemacpp::bind(std::make_shared<docs::Tools>(*std::move(folder))));
  if (!tools) {
    std::cerr << tools.error().message << '\n';
    return 1;
  }
  mcp::Server server{*std::move(tools),
                     {.name = "docs-server",
                      .version = DOCS_SERVER_VERSION,
                      .instructions = std::move(instructions)}};
  // The answers are the only thing on standard output. The log is on standard error.
  server.serve(std::cin, std::cout);
  return 0;
}
