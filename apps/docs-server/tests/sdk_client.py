# /// script
# requires-python = ">=3.10"
# dependencies = ["mcp==2.4.0"]
# ///
"""Runs the server with the official MCP client, once for each way to connect.

usage: uv run sdk_client.py <docs-server> <folder> [<name to leave out>...]

(or `pipx run`, or any Python that has the `mcp` package). The client checks every
message against the protocol's types, and every structured result against the output
schema of its tool. This script calls each tool rightly and wrongly on whatever
documents the folder has, and prints what went over the wire.
"""

import asyncio
import json
import sys

from jsonschema import Draft202012Validator
from mcp import Client, MCPError, StdioServerParameters

SERVER = StdioServerParameters(command=sys.argv[1], args=sys.argv[2:])


def short(value) -> str:
    text = value if isinstance(value, str) else json.dumps(value, ensure_ascii=False)
    return repr(text if len(text) < 160 else text[:160] + " ...")


async def session(mode: str, version: str) -> None:
    async with Client(SERVER, mode=mode, read_timeout_seconds=20) as client:
        print(f"\n== mode {mode!r}: version {client.protocol_version}")
        assert client.protocol_version == version, client.protocol_version
        if mode != version:  # A client that names the version asks nothing first.
            assert client.server_info.name == "docs-server"
            assert "search_documents" in client.instructions

        tools = {tool.name: tool for tool in (await client.list_tools()).tools}
        for tool in tools.values():
            Draft202012Validator.check_schema(tool.input_schema)
            arguments = ", ".join(tool.input_schema["properties"])
            result = tool.output_schema["type"] if tool.output_schema else "text"
            print(f"{tool.name}({arguments}) -> {result}")
            assert tool.annotations.read_only_hint

        async def call(name: str, arguments: dict, fails: bool = False):
            if not fails:
                Draft202012Validator(tools[name].input_schema).validate(arguments)
            result = await client.call_tool(name, arguments)
            print(f"> {name} {json.dumps(arguments)}")
            print(f"  {'refused: ' if fails else ''}{short(result.content[0].text)}")
            assert result.is_error == fails, result
            if not fails and tools[name].output_schema:
                assert json.loads(result.content[0].text) == result.structured_content
            return result.content[0].text

        listed = json.loads(await call("list_documents", {}))
        assert listed, "the folder has no documents"
        longest = max(listed, key=lambda document: document["lines"])["path"]
        outline = json.loads(
            await call("outline_document", {"document": longest, "max_level": 2})
        )
        section = outline[-1]
        text = await call(
            "read_document",
            {"document": longest, "section": section["section"], "max_lines": 1000},
        )
        assert section["heading"] in text.splitlines()[0]
        query = {"query": section["heading"], "document": longest, "match": "phrase"}
        assert json.loads(await call("search_documents", query))["total"] >= 1

        await call("list_documents", {"folder": "no/such/folder"}, fails=True)
        await call("outline_document", {"document": longest, "max_level": 7}, fails=True)
        await call("search_documents", {"query": "", "match": "regex"}, fails=True)
        await call("read_document", {"document": "../" + longest}, fails=True)
        await call("read_document", {}, fails=True)
        try:
            await client.call_tool("no_such_tool", {})
        except MCPError as error:
            print(f"> no_such_tool\n  error {error.code}: {short(error.message)}")
            assert error.code == -32602
        else:
            raise AssertionError("an unknown tool was accepted")
        if version == "2025-11-25":
            await client.send_ping()


async def main() -> None:
    await session("legacy", "2025-11-25")  # The handshake, as older clients do it.
    await session("auto", "2026-07-28")  # Probes with server/discover.
    await session("2026-07-28", "2026-07-28")  # Asks for the tools at once.


asyncio.run(main())
print("\nall sessions passed")
