# An MCP server for any set of tools

`server.cpp`, `server.hpp` and `protocol.hpp` serve a `schemacpp::ToolSet` over MCP's
standard input and output. They know nothing of the tools, so copy them into a project
and give the server your own:

```cpp
auto tools = schemacpp::ToolSet<>::make(schemacpp::bind<^^my_tools>());
mcp::Server server{*std::move(tools), {.name = "mine", .version = "1"}};
server.serve(std::cin, std::cout);
```

`notes.hpp` has the tools of the example, a notebook that lasts as long as the server
runs. Between them they take and return most of what a tool can: a struct with defaults,
enums, optionals and limits, a plain parameter, an object, a list, text, nothing, and a
refusal that tells the model what to do next.

It is a CMake project of its own, as a consumer of the library would have it. The build
of the library does not include it.

## Build and try it

It needs GCC 16.2 or newer and CMake 3.30 or newer. From the root of the repository:

```sh
cmake -S examples/mcp-server -B build/mcp-server -DSCHEMACPP_SOURCE_DIR=$PWD
cmake --build build/mcp-server
ctest --test-dir build/mcp-server --output-on-failure   # needs Python 3.10
```

With schema-cpp installed, give `-DCMAKE_PREFIX_PATH=<prefix>` in place of
`-DSCHEMACPP_SOURCE_DIR`. To use it from Claude Code:

```sh
claude mcp add notes -- $PWD/build/mcp-server/mcp-notes
```

## Protocol

It speaks MCP 2026-07-28, and 2025-11-25 and 2025-06-18 with clients that open with
`initialize`. It offers tools and nothing else: no resources, prompts, progress or
tasks. The list of tools never changes, so there is nothing to subscribe to. A call is
answered before the next message is read, so there is never one to cancel. It gives no
hints about its tools, such as that one only reads, so a client takes each for one that
may change something.

What it does with a result:

- A string is sent as text alone. As structured content too, a client would get it twice.
- An object is sent as structured content with its schema, and as JSON text.
- A list, or any other value, is sent like an object to a client of 2026-07-28. The older
  versions allow only objects, so there it has no schema and is only JSON text. It is not
  wrapped in an object: the model reads the text either way.

## Tests

`tests/server_test.py` needs only Python, and CI runs it. `tests/sdk_client.py` runs the
server with the official Python client, which checks each message and each result against
the published schemas. Run it after a change to the server, or to how the library encodes
or binds tools:

```sh
uv run examples/mcp-server/tests/sdk_client.py build/mcp-server/mcp-notes
```
