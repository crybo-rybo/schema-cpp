#pragma once

#include <cstdint>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/// The JSON-RPC and MCP messages that a server with nothing but tools reads and
/// writes, for the protocol versions 2025-11-25 and 2026-07-28.
namespace mcp {

using namespace schemacpp::annotations;
using schemacpp::Json;
using schemacpp::JsonObject;
using schemacpp::literal;

// clang-format does not know annotations, and tears them from what they annotate.
// clang-format off

// ---- What a client sends ----------------------------------------------------

using Id = std::variant<std::int64_t, std::string>;

struct [[= ignore_unknown]] Request {
  literal<"2.0"> jsonrpc;
  /// Absent in a notification, which gets no answer.
  [[= skip_null]] std::optional<Id> id{};
  std::string method;
  JsonObject params{};
};

/// What a client of 2026-07-28 says with every request. An older one says none of it.
struct [[= ignore_unknown, = skip_null]] RequestMeta {
  [[= name{"io.modelcontextprotocol/protocolVersion"}]]
  std::optional<std::string> protocol_version{};
  [[= name{"io.modelcontextprotocol/clientCapabilities"}]]
  std::optional<JsonObject> client_capabilities{};
};

struct [[= ignore_unknown]] AnyParams {
  [[= name{"_meta"}]] RequestMeta meta{};
};

struct [[= ignore_unknown, = rename_all{camel_case}]] InitializeParams {
  std::string protocol_version;
};

struct [[= ignore_unknown]] CallParams {
  std::string name;
  JsonObject arguments{};
};

// ---- What the server answers ------------------------------------------------

struct Implementation {
  std::string_view name;
  std::string_view version;
};

struct Capabilities {
  struct Tools {};
  Tools tools{};
};

struct [[= rename_all{camel_case}]] InitializeResult {
  std::string_view protocol_version;
  Capabilities capabilities{};
  Implementation server_info;
  std::string_view instructions;
};

struct [[= rename_all{camel_case}]] DiscoverResult {
  std::span<const std::string_view> supported_versions;
  Capabilities capabilities{};
  std::string_view instructions;
};

/// The same for every tool of this server: it reads files in one folder, and no more.
struct [[= rename_all{camel_case}]] ToolAnnotations {
  literal<true> read_only_hint{};
  literal<false> open_world_hint{};
};

struct [[= rename_all{camel_case}, = skip_null]] ListedTool {
  std::string_view name;
  std::optional<std::string> title;
  std::string_view description;
  const Json& input_schema;
  std::optional<Json> output_schema;
  ToolAnnotations annotations{};
};

struct ToolList {
  std::vector<ListedTool> tools;
};

struct TextContent {
  literal<"text"> type{};
  std::string text;
};

struct [[= rename_all{camel_case}, = skip_null]] CallResult {
  std::vector<TextContent> content;
  std::optional<Json> structured_content;
  bool is_error{};
};

struct EmptyResult {};

/// Adds what 2026-07-28 wants in every result.
template <typename Body> struct [[= rename_all{camel_case}]] Complete {
  struct Meta {
    [[= name{"io.modelcontextprotocol/serverInfo"}]] Implementation server_info;
  };

  [[= flatten]] Body body;
  literal<"complete"> result_type{};
  [[= name{"_meta"}]] Meta meta;
};

/// Adds what 2026-07-28 wants in a result that a client may keep for a while.
template <typename Body> struct [[= rename_all{camel_case}]] Cacheable {
  [[= flatten]] Body body;
  std::int64_t ttl_ms{};
  literal<"public"> cache_scope{};
};

struct [[= skip_null]] RpcError {
  int code;
  std::string message;
  std::optional<Json> data{};
};

struct UnsupportedVersion {
  std::span<const std::string_view> supported;
  std::string requested;
};

struct ResultResponse {
  literal<"2.0"> jsonrpc{};
  Id id;
  Json result;
};

struct ErrorResponse {
  literal<"2.0"> jsonrpc{};
  /// Null if the request was too broken to have one.
  std::optional<Id> id;
  RpcError error;
};

// clang-format on

} // namespace mcp
