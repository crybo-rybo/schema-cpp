// The host owns the envelope. Scrydantic owns argument decoding and invocation.
#include <expected>
#include <iostream>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>

namespace catalog {
[[= scrydantic::tool{"Look up a product name"}]] scrydantic::Result<std::string>
    lookup(int id) {
  if (id < 1) {
    return scrydantic::fail("choose a positive id", "catalog rejected the id");
  }
  if (id == 7) {
    return std::unexpected(scrydantic::Error{.message = "catalog database is offline"});
  }
  return "tea";
}
} // namespace catalog

namespace {
std::string dispatch(const scrydantic::ToolSet<>& tools, std::string_view text) {
  const auto envelope = scrydantic::JsonView::parse(text);
  if (!envelope || envelope->kind() != scrydantic::JsonKind::object) {
    return "invalid envelope";
  }
  const auto name = envelope->find("name");
  const auto args = envelope->find("arguments");
  if (!name || !name->string() || !args ||
      args->kind() != scrydantic::JsonKind::object) {
    return "invalid envelope";
  }
  // The name borrows from the document. Pass the original subtree directly.
  const auto answer = tools.invoke(*name->string(), *args);
  if (answer) {
    return answer->text;
  }
  const auto& error = answer.error();
  std::clog << error.message << '\n';
  // The same routing as the guide's stage table: only these stages carry a
  // model message, and an empty one means the caller cannot fix the failure.
  using scrydantic::ErrorStage;
  switch (error.stage) {
  case ErrorStage::arguments:
    return "check arguments: " + error.model_message;
  case ErrorStage::unknown_tool:
  case ErrorStage::supplier:
  case ErrorStage::handler:
    if (!error.model_message.empty()) {
      return "refused: " + error.model_message;
    }
    break;
  default:
    break;
  }
  return "host failure";
}
} // namespace

int main() {
  const auto tools = scrydantic::ToolSet<>::make(scrydantic::bind<^^catalog>());
  if (!tools) {
    std::cerr << tools.error().message << '\n';
    return 1;
  }
  struct Exchange {
    std::string_view request;
    std::string_view expected;
  };
  constexpr Exchange cases[] = {
      {"{", "invalid envelope"},
      {R"({"arguments":{}})", "invalid envelope"},
      {R"({"name":1,"arguments":{}})", "invalid envelope"},
      {R"({"name":"lookup"})", "invalid envelope"},
      {R"({"name":"lookup","arguments":[]})", "invalid envelope"},
      {R"({"name":"other","arguments":{}})",
       R"(refused: unknown tool "other"; known tools: lookup)"},
      {R"({"name":"lookup","arguments":{"id":"x"}})",
       "check arguments: $.id must be an integer"},
      {R"({"name":"lookup","arguments":{"id":0}})", "refused: choose a positive id"},
      {R"({"name":"lookup","arguments":{"id":7}})", "host failure"},
      {R"({"name":"lookup","arguments":{"id":1}})", R"("tea")"},
  };
  for (const auto& [input, expected] : cases) {
    const auto response = dispatch(*tools, input);
    if (response != expected) {
      return 1;
    }
    std::cout << response << '\n';
  }
  // When the host receives only the arguments, a text call works too.
  const auto direct = tools->invoke("lookup", R"({"id":1})");
  return direct && direct->text == R"("tea")" ? 0 : 1;
}
