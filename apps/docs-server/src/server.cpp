#include "server.hpp"

#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <expected>
#include <iostream>
#include <schemacpp/schemacpp.hpp>
#include <span>
#include <utility>

namespace mcp {
namespace {

using schemacpp::BoundTool;
using schemacpp::ErrorStage;
using schemacpp::JsonView;
using schemacpp::ToolSet;

// Codes from JSON-RPC, and one from MCP.
constexpr int parse_error = -32700;
constexpr int invalid_request = -32600;
constexpr int method_not_found = -32601;
constexpr int invalid_params = -32602;
constexpr int internal_error = -32603;
constexpr int unsupported_protocol_version = -32022;

// Newest first. The first has no handshake. 2025-06-18 has every message that this
// server uses in the same form as 2025-11-25.
constexpr std::array<std::string_view, 3> versions{"2026-07-28", "2025-11-25",
                                                   "2025-06-18"};
constexpr std::string_view modern_version = versions.front();
constexpr std::span handshake_versions = std::span{versions}.subspan(1);

// The tools stay the same for as long as the server runs, but a new build may change
// them, so a client should not keep the list for long.
constexpr std::int64_t cache_ms = 60'000;

using Reply = std::expected<Json, RpcError>;

std::unexpected<RpcError> refusal(const int code, std::string message) {
  return std::unexpected{RpcError{.code = code, .message = std::move(message)}};
}

// Verbatim, because the canonical form sorts the properties of an embedded schema.
Reply written(const auto& result) {
  auto json = schemacpp::encode_verbatim(result);
  if (!json) {
    std::cerr << "a result cannot be written: " << json.error().message << '\n';
    return refusal(internal_error, "the result cannot be written as JSON");
  }
  return *std::move(json);
}

template <typename Body> Complete<Body> complete(Body body, const ServerInfo& info) {
  return {.body = std::move(body),
          .meta = {.server_info = {.name = info.name, .version = info.version}}};
}

template <typename Params>
std::expected<Params, RpcError> params_of(const Request& request) {
  auto params = schemacpp::decode<Params>(request.params.text);
  if (!params) {
    return refusal(invalid_params,
                   request.method + " params: " + params.error().model_message);
  }
  return *std::move(params);
}

Reply initialize(const Request& request, const ServerInfo& info) {
  return params_of<InitializeParams>(request).and_then(
      [&](const InitializeParams& params) {
        // A client that asks for another version is told the newest that has a
        // handshake, and decides whether it can go on.
        const bool known =
            std::ranges::contains(handshake_versions, params.protocol_version);
        return written(InitializeResult{
            .protocol_version =
                known ? params.protocol_version : handshake_versions.front(),
            .server_info = {.name = info.name, .version = info.version},
            .instructions = info.instructions,
        });
      });
}

Reply discover(const ServerInfo& info) {
  const DiscoverResult result{.supported_versions = versions,
                              .instructions = info.instructions};
  return written(complete(Cacheable{.body = result, .ttl_ms = cache_ms}, info));
}

// Whether a tool's result is structured content. A string is not: a client would get
// the same text twice, and the second time with its line ends escaped. Before
// 2026-07-28 the result had to be an object. A tool that returns anything else has no
// output schema there, and its result is only in the text, as JSON.
bool is_structured(const BoundTool<>& tool, const bool modern) {
  if (!tool.output_schema) {
    return false;
  }
  const auto schema = JsonView::parse(*tool.output_schema);
  const auto type = schema ? schema->find("type") : std::nullopt;
  const auto name = type ? type->string() : std::nullopt;
  return modern ? name != "string" : name == "object";
}

Reply list_tools(const ToolSet<>& tools, const ServerInfo& info, const bool modern) {
  ToolList list{};
  for (const auto& tool : tools.tools()) {
    list.tools.push_back({
        .name = tool.name,
        .title = tool.title.empty() ? std::nullopt : std::optional{tool.title},
        .description = tool.description,
        .input_schema = tool.input_schema,
        .output_schema =
            is_structured(tool, modern) ? tool.output_schema : std::nullopt,
    });
  }
  if (!modern) {
    return written(list);
  }
  return written(
      complete(Cacheable{.body = std::move(list), .ttl_ms = cache_ms}, info));
}

// Runs a tool. What it throws goes to the log, as the library lets it through.
schemacpp::Result<Json> run(const ToolSet<>& tools, const CallParams& call) {
  try {
    return tools.invoke(call.name, call.arguments.text);
  } catch (const std::exception& thrown) {
    return schemacpp::fail("", call.name + " threw: " + thrown.what());
  }
}

CallResult failed_call(std::string text) {
  return {.content = {{.text = std::move(text)}},
          .structured_content = std::nullopt,
          .is_error = true};
}

std::expected<CallResult, RpcError>
call_tool(const ToolSet<>& tools, const CallParams& call, const bool modern) {
  const auto result = run(tools, call);
  if (result) {
    const auto text = schemacpp::decode<std::string>(*result);
    const bool structured = is_structured(*tools.find(call.name), modern);
    return CallResult{
        .content = {{.text = text ? *text : result->text}},
        .structured_content = structured ? std::optional{*result} : std::nullopt,
    };
  }
  const auto& error = result.error();
  if (error.stage == ErrorStage::unknown_tool) {
    return refusal(invalid_params, error.model_message);
  }
  // An error that the model can act on has a message for it. Any other is a bug here.
  if (!error.model_message.empty()) {
    return failed_call(error.model_message);
  }
  std::cerr << "tool failed: " << error.message << '\n';
  return failed_call("the tool failed");
}

Reply call_tool(const Request& request, const ToolSet<>& tools, const ServerInfo& info,
                const bool modern) {
  return params_of<CallParams>(request)
      .and_then([&](const CallParams& call) { return call_tool(tools, call, modern); })
      .and_then([&](const CallResult& result) {
        return modern ? written(complete(result, info)) : written(result);
      });
}

// Checks what every request of 2026-07-28 says about itself.
std::optional<RpcError> meta_problem(const RequestMeta& meta) {
  if (*meta.protocol_version != modern_version) {
    const UnsupportedVersion data{.supported = versions,
                                  .requested = *meta.protocol_version};
    return RpcError{.code = unsupported_protocol_version,
                    .message = "unsupported protocol version",
                    .data = written(data).value_or(Json{"null"})};
  }
  if (!meta.client_capabilities) {
    return RpcError{.code = invalid_params,
                    .message =
                        "_meta needs io.modelcontextprotocol/clientCapabilities"};
  }
  return std::nullopt;
}

Reply dispatch(const Request& request, const ToolSet<>& tools, const ServerInfo& info,
               bool& initialized) {
  const auto params = params_of<AnyParams>(request);
  if (!params) {
    return std::unexpected{params.error()};
  }
  const bool modern = params->meta.protocol_version.has_value();
  if (modern) {
    if (auto problem = meta_problem(params->meta)) {
      return std::unexpected{*std::move(problem)};
    }
    if (request.method == "server/discover") {
      return discover(info);
    }
  } else if (request.method == "initialize") {
    auto reply = initialize(request, info);
    initialized = initialized || reply.has_value();
    return reply;
  } else if (request.method == "ping") {
    return written(EmptyResult{});
  } else if (!initialized) {
    return refusal(invalid_params,
                   "_meta needs io.modelcontextprotocol/protocolVersion, unless the "
                   "client has sent initialize");
  }
  if (request.method == "tools/list") {
    return list_tools(tools, info, modern);
  }
  if (request.method == "tools/call") {
    return call_tool(request, tools, info, modern);
  }
  return refusal(method_not_found, "unknown method " + request.method);
}

std::string error_line(std::optional<Id> id, RpcError error) {
  return written(ErrorResponse{.id = std::move(id), .error = std::move(error)})
      .value()
      .text;
}

// The id of a message that is not a request otherwise, to answer it all the same.
std::optional<Id> id_of(const JsonView& message) {
  const auto view = message.find("id");
  if (!view) {
    return std::nullopt;
  }
  auto id = schemacpp::decode<Id>(*view);
  return id ? std::optional{*std::move(id)} : std::nullopt;
}

} // namespace

Server::Server(ToolSet<> tools, ServerInfo info)
    : tools_{std::move(tools)}, info_{std::move(info)} {}

std::optional<std::string> Server::answer(const std::string_view message) {
  const auto view = JsonView::parse(message);
  if (!view) {
    return error_line(std::nullopt,
                      {.code = parse_error, .message = view.error().message});
  }
  const auto request = schemacpp::decode<Request>(*view);
  if (!request) {
    return error_line(id_of(*view),
                      {.code = invalid_request,
                       .message = "not a request: " + request.error().model_message});
  }
  if (!request->id) {
    // An optional member may be null, but only a message without an id is a
    // notification. None of those changes anything here.
    if (view->find("id")) {
      return error_line(std::nullopt,
                        {.code = invalid_request, .message = "the id is null"});
    }
    return std::nullopt;
  }
  auto line =
      dispatch(*request, tools_, info_, initialized_).and_then([&](Json result) {
        return written(ResultResponse{.id = *request->id, .result = std::move(result)});
      });
  // A tool may return raw JSON with line ends in it, and a message is one line. What
  // was written is valid JSON, and no deeper than allowed, so compacting cannot fail.
  return line ? schemacpp::compact_json(line->text)
              : error_line(request->id, line.error());
}

void Server::serve(std::istream& in, std::ostream& out) {
  for (std::string line; std::getline(in, line);) {
    if (line.find_first_not_of(" \t\r") == std::string::npos) {
      continue;
    }
    if (const auto reply = answer(line)) {
      out << *reply << '\n' << std::flush;
    }
  }
}

} // namespace mcp
