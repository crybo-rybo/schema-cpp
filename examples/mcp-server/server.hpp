#pragma once

#include <iosfwd>
#include <optional>
#include <schemacpp/tools.hpp>
#include <string>
#include <string_view>

namespace mcp {

struct ServerInfo {
  std::string name{};
  std::string version{};
  /// Tells the model what the tools are for and how they work together.
  std::string instructions{};
};

/// Answers MCP messages about a set of tools, one at a time. It speaks 2026-07-28, and
/// 2025-11-25 and 2025-06-18 to a client that opens with `initialize`.
class Server {
public:
  Server(schemacpp::ToolSet<> tools, ServerInfo info);

  /// The answer to one message, or nothing if it needs none.
  [[nodiscard]] std::optional<std::string> answer(std::string_view message);

  /// Answers every line of `in` on `out`, until `in` ends.
  void serve(std::istream& in, std::ostream& out);

private:
  schemacpp::ToolSet<> tools_;
  ServerInfo info_;
  bool initialized_{};
};

} // namespace mcp
