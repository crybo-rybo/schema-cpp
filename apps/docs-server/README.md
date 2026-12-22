# docs-server

An MCP server that lets a model find its way through a folder of Markdown files
without loading them whole. It searches, outlines, and reads one section at a time. It
only reads, and only files below that folder.

It is a project of its own, built on [schema-cpp](../../README.md), and lives in that
repository for now.

## Build

It needs GCC 16.2 or newer and CMake 3.30 or newer. From the root of the schema-cpp
repository:

```sh
cmake -S apps/docs-server -B build/docs-server -DSCHEMACPP_SOURCE_DIR=$PWD
cmake --build build/docs-server
ctest --test-dir build/docs-server --output-on-failure   # needs Python 3.10
```

With schema-cpp installed, give `-DCMAKE_PREFIX_PATH=<prefix>` in place of
`-DSCHEMACPP_SOURCE_DIR`. To run the server on a machine without GCC 16's libraries, add
`-DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"`.

## Connect it to a client

The server talks over its standard input and output. The client starts it, with the
folder as the first argument. For Claude Code:

```sh
claude mcp add docs -- /path/to/build/docs-server/docs-server /path/to/project build
```

For a client that is set up by a file:

```json
{
  "mcpServers": {
    "docs": {
      "command": "/path/to/build/docs-server/docs-server",
      "args": ["/path/to/project", "build"]
    }
  }
}
```

Any argument after the folder is a name to leave out, wherever it turns up: here a build
directory, which may hold the documents of other projects.

## The tools

| Tool | Arguments | Result |
|---|---|---|
| `list_documents` | `folder` | path, title and length of each document |
| `search_documents` | `query`, `document`, `match` (`words` or `phrase`), `limit` | the sections that match, best first, with the line that matches best |
| `outline_document` | `document`, `max_level` | the sections, with the line and length of each |
| `read_document` | `document`, `section`, `from_line`, `max_lines` | the Markdown text, up to about 40,000 characters at a time |

A section goes by its anchor, as in `guide.md#strict-schemas`, or by its heading.

- **Documents** are the `.md` and `.markdown` files in UTF-8. Hidden files and
  directories are left out, and so are symbolic links, even those that stay in the
  folder. A file that is not UTF-8 is named in the log, which is standard error.
- **Nothing is kept between calls**, so an edit shows at once. Each call reads the folder
  again, which suits hundreds of documents, not a hundred thousand.
- **Headings** are those written with `#`. Underlined ones are not found.
- **Search** ignores case for the letters A to Z only.

## Protocol

It speaks MCP 2026-07-28, and 2025-11-25 and 2025-06-18 with clients that open with
`initialize`. It offers tools and nothing else: no resources, prompts, progress or
tasks. The list of tools never changes, so there is nothing to subscribe to. A call is
answered before the next message is read, so there is never one to cancel.

`src/server.cpp` serves any `schemacpp::ToolSet`. What it does with a result:

- A string is sent as text alone. As structured content too, a client would get it twice.
- An object is sent as structured content with its schema, and as JSON text.
- A list, or any other value, is sent like an object to a client of 2026-07-28. The older
  versions allow only objects, so there it has no schema and is only JSON text. It is not
  wrapped in an object: the model reads the text either way.

## Check it with a real client

`tests/server_test.py` needs only Python, and CI runs it. `tests/sdk_client.py` runs the
server with the official Python client, which checks each message and each result against
the published schemas. Run it after changing `src/protocol.hpp` or `src/server.cpp`:

```sh
uv run apps/docs-server/tests/sdk_client.py build/docs-server/docs-server . build
```
