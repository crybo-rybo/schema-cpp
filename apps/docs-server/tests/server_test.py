"""Tests the built server as a client sees it: messages in, messages out.

usage: server_test.py <docs-server> <docs-server-odd-tools> [unittest arguments]

Needs nothing but Python. sdk_client.py runs the server with the official MCP client.
"""

import json
import os
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

DOCS_SERVER, ODD_TOOLS = sys.argv[1:3]

INITIALIZE = {"id": 0, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}}
META = {
    "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientCapabilities": {},
}


def run(command, messages):
    """Sends the messages, each a str or a dict without `jsonrpc`, and ends the input.

    Returns the answers. Every line of the output has to be one.
    """
    lines = [m if isinstance(m, str) else json.dumps({"jsonrpc": "2.0", **m}) for m in messages]
    done = subprocess.run(
        command, input="\n".join(lines).encode(), capture_output=True, timeout=30
    )
    assert done.returncode == 0, (done.returncode, done.stderr)
    assert not done.stdout or done.stdout.endswith(b"\n")
    answers = [json.loads(line) for line in done.stdout.decode().split("\n")[:-1]]
    assert all(answer["jsonrpc"] == "2.0" for answer in answers), answers
    run.log = done.stderr.decode()
    return answers


def legacy(command, *messages):
    return run(command, [INITIALIZE, *messages])[1:]


def modern(command, *messages):
    return run(command, [{**m, "params": {**m.get("params", {}), "_meta": META}} for m in messages])


def call(name, id=1, **arguments):
    return {"id": id, "method": "tools/call", "params": {"name": name, "arguments": arguments}}


class Protocol(unittest.TestCase):
    """What the server does with any tools. The odd ones are enough for it."""

    def test_handshake(self):
        for asked, given in [
            ("2025-11-25", "2025-11-25"),
            ("2025-06-18", "2025-06-18"),
            ("2024-11-05", "2025-11-25"),
        ]:
            message = {**INITIALIZE, "params": {"protocolVersion": asked, "capabilities": {}}}
            [answer] = run([ODD_TOOLS], [message])
            self.assertEqual(answer["result"]["protocolVersion"], given)
            self.assertEqual(answer["result"]["capabilities"], {"tools": {}})

    def test_an_answer_has_the_id_of_its_request(self):
        ids = [7, "7", -1, "", 2**53]
        answers = run([ODD_TOOLS], [{"id": id, "method": "ping"} for id in ids])
        self.assertEqual([(a["id"], a["result"]) for a in answers], [(id, {}) for id in ids])

    def test_a_notification_gets_no_answer(self):
        messages = [
            {"method": "notifications/initialized"},
            {"method": "notifications/cancelled", "params": {"requestId": 0}},
            {"method": "ping"},
            {"method": "no such method"},
            "",
        ]
        self.assertEqual(legacy([ODD_TOOLS], *messages), [])

    def test_protocol_errors(self):
        for message, code, id in [
            ('{"jsonrpc":"2.0","id":1,', -32700, None),
            ('"\\ud800"', -32700, None),
            ("[]", -32600, None),
            ('{"id":1,"method":"ping"}', -32600, 1),
            ({"id": "a"}, -32600, "a"),
            ({"id": None, "method": "ping"}, -32600, None),
            ({"id": 1.5, "method": "ping"}, -32600, None),
            ({"id": 2, "method": "ping", "params": [1]}, -32600, 2),
            ({"id": 3, "method": "resources/list"}, -32601, 3),
            ({"id": 4, "method": "tools/call"}, -32602, 4),
            ({"id": 5, "method": "tools/call", "params": {"name": "scalar", "arguments": []}}, -32602, 5),
            (call("no such tool", 6), -32602, 6),
        ]:
            with self.subTest(message=message):
                # The ping shows that the server still answers after the error.
                error, pong = legacy([ODD_TOOLS], message, {"id": 9, "method": "ping"})
                self.assertEqual((error["error"]["code"], error["id"]), (code, id))
                self.assertEqual(pong["id"], 9)

    def test_the_first_request_says_which_version_it_speaks(self):
        [answer] = run([ODD_TOOLS], [{"id": 1, "method": "tools/list"}])
        self.assertEqual(answer["error"]["code"], -32602)

    def test_2026_07_28(self):
        discovered, listed, called, ping = modern(
            [ODD_TOOLS],
            {"id": 1, "method": "server/discover"},
            {"id": 2, "method": "tools/list"},
            call("scalar"),
            {"id": 3, "method": "ping"},
        )
        self.assertEqual(discovered["result"]["supportedVersions"][0], "2026-07-28")
        for answer in discovered, listed, called:
            self.assertEqual(answer["result"]["resultType"], "complete")
            self.assertEqual(
                answer["result"]["_meta"]["io.modelcontextprotocol/serverInfo"]["name"], "odd-tools"
            )
        for answer in discovered, listed:
            self.assertGreaterEqual(answer["result"]["ttlMs"], 0)
            self.assertEqual(answer["result"]["cacheScope"], "public")
        self.assertEqual(ping["error"]["code"], -32601)

    def test_what_a_2026_07_28_request_must_say(self):
        def ask(meta):
            [answer] = run(
                [ODD_TOOLS], [{"id": 1, "method": "tools/list", "params": {"_meta": meta}}]
            )
            return answer["error"]

        error = ask({**META, "io.modelcontextprotocol/protocolVersion": "1900-01-01"})
        self.assertEqual(error["code"], -32022)
        self.assertEqual(error["data"]["requested"], "1900-01-01")
        self.assertIn("2026-07-28", error["data"]["supported"])
        version_alone = {"io.modelcontextprotocol/protocolVersion": "2026-07-28"}
        self.assertEqual(ask(version_alone)["code"], -32602)

    def test_what_each_version_says_about_a_result(self):
        """2025-11-25 takes only objects as structured content, and a string is only text."""

        def structured(session, command):
            [listed] = session(command, {"id": 1, "method": "tools/list"})
            return {t["name"]: t["outputSchema"] for t in listed["result"]["tools"] if "outputSchema" in t}

        with tempfile.TemporaryDirectory() as folder:
            old = structured(legacy, [DOCS_SERVER, folder])
            new = structured(modern, [DOCS_SERVER, folder])
        self.assertEqual(list(old), ["search_documents"])
        self.assertEqual(old["search_documents"]["type"], "object")
        self.assertEqual(list(new), ["list_documents", "outline_document", "search_documents"])
        self.assertEqual(structured(legacy, [ODD_TOOLS]), {})
        self.assertIn("scalar", structured(modern, [ODD_TOOLS]))

        [old] = legacy([ODD_TOOLS], call("scalar"))
        [new] = modern([ODD_TOOLS], call("scalar"))
        self.assertEqual(old["result"], {"content": [{"type": "text", "text": "42"}], "isError": False})
        self.assertEqual(new["result"]["content"], old["result"]["content"])
        self.assertEqual(new["result"]["structuredContent"], 42)

    def test_a_title_is_listed_if_there_is_one(self):
        [listed] = legacy([ODD_TOOLS], {"id": 1, "method": "tools/list"})
        titles = {t["name"]: t["title"] for t in listed["result"]["tools"] if "title" in t}
        self.assertEqual(titles, {"scalar": "The answer"})

    def test_a_tool_that_fails_tells_the_model_nothing_but_that(self):
        for name, detail in [("throws", "a secret detail"), ("not_a_number", "finite")]:
            with self.subTest(name=name):
                failed, after = legacy([ODD_TOOLS], call(name), call("scalar"))
                self.assertTrue(failed["result"]["isError"])
                self.assertEqual(failed["result"]["content"][0]["text"], "the tool failed")
                self.assertIn(detail, run.log)
                self.assertFalse(after["result"]["isError"])

    def test_an_answer_is_one_line(self):
        [answer] = modern([ODD_TOOLS], call("lines"))
        self.assertEqual(list(answer["result"]["structuredContent"].items()), [("b", 1), ("a", [2])])

    def test_a_result_too_deep_for_a_message_is_still_answered(self):
        """Raw JSON at the limit fits in a text, but not in the structure of a message."""
        deep, after = modern([ODD_TOOLS], call("deep"), call("scalar", 2))
        self.assertEqual((deep["id"], deep["error"]["code"]), (1, -32603))
        self.assertIn("256 deep", run.log)
        self.assertFalse(after["result"]["isError"])
        [deep] = legacy([ODD_TOOLS], call("deep"))
        self.assertEqual(deep["result"]["content"][0]["text"], "[" * 256 + "]" * 256)

    def test_a_large_answer(self):
        large, after = legacy([ODD_TOOLS], call("large"), call("scalar", 2))
        self.assertEqual(large["result"]["content"][0]["text"], "x" * 1_000_000)
        self.assertEqual(after["id"], 2)

    def test_an_answer_does_not_wait_for_the_end_of_the_input(self):
        with subprocess.Popen([ODD_TOOLS], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as server:
            # Ends the wait for an answer that never comes.
            timer = threading.Timer(10, server.kill)
            self.addCleanup(timer.cancel)
            timer.start()
            for id in range(3):
                server.stdin.write(b'{"jsonrpc":"2.0","id":%d,"method":"ping"}\r\n' % id)
                server.stdin.flush()
                self.assertEqual(json.loads(server.stdout.readline())["id"], id)
            server.stdin.close()
            self.assertEqual(server.wait(timeout=10), 0)


GUIDE = """\
Above the first heading.

# Guide to `things`

Intro.

## Install ##

```sh
# not a heading
~~~
```

Run the installer.

### On [Linux](https://example.com/linux)

Use the package.

## Use C#

Run it. The package has more.

## Install

Again.
"""


class Documents(unittest.TestCase):
    """The tools, over a small folder."""

    def setUp(self):
        outside = tempfile.TemporaryDirectory()
        self.addCleanup(outside.cleanup)
        self.outside = Path(outside.name).resolve()
        self.folder = self.outside / "docs"
        self.write("guide.md", GUIDE)
        self.write("notes/a.md", "# A\r\nOne line.\r\n")
        (self.outside / "secret.md").write_text("# Secret\npassword\n")

    def write(self, path, text):
        file = self.folder / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(text if isinstance(text, bytes) else text.encode())

    def call(self, name, *names_to_skip, **arguments):
        [answer] = modern([DOCS_SERVER, self.folder, *names_to_skip], call(name, **arguments))
        return answer["result"]

    def ask(self, name, *names_to_skip, **arguments):
        """The result, as the program that wrote it meant it."""
        result = self.call(name, *names_to_skip, **arguments)
        self.assertFalse(result["isError"], result)
        text = result["content"][0]["text"]
        if "structuredContent" in result:
            self.assertEqual(json.loads(text), result["structuredContent"])
        return result.get("structuredContent", text)

    def refused(self, name, **arguments):
        result = self.call(name, **arguments)
        self.assertTrue(result["isError"], result)
        return result["content"][0]["text"]

    def paths(self, *names_to_skip):
        return [document["path"] for document in self.ask("list_documents", *names_to_skip)]

    def test_a_schema_keeps_the_order_of_the_members(self):
        [listed] = legacy([DOCS_SERVER, self.folder], {"id": 1, "method": "tools/list"})
        schemas = {tool["name"]: tool["inputSchema"] for tool in listed["result"]["tools"]}
        self.assertEqual(
            list(schemas["search_documents"]["properties"]), ["query", "document", "match", "limit"]
        )
        self.assertEqual(
            list(schemas["read_document"]["properties"]),
            ["document", "section", "from_line", "max_lines"],
        )

    def test_list(self):
        self.assertEqual(
            self.ask("list_documents"),
            [
                {"path": "guide.md", "title": "Guide to `things`", "lines": 26},
                {"path": "notes/a.md", "title": "A", "lines": 2},
            ],
        )
        for folder in "notes", "notes/":
            self.assertEqual(len(self.ask("list_documents", folder=folder)), 1)
        self.assertIn("note", self.refused("list_documents", folder="note"))
        self.assertEqual(self.paths("notes", "other"), ["guide.md"])

    def test_outline(self):
        def outline(**arguments):
            keys = "section", "heading", "level", "line", "lines"
            sections = self.ask("outline_document", document="guide.md", **arguments)
            return [tuple(section[key] for key in keys) for section in sections]

        everything = [
            ("guide-to-things", "Guide to `things`", 1, 3, 24),
            ("install", "Install", 2, 7, 13),
            ("on-linux", "On [Linux](https://example.com/linux)", 3, 16, 4),
            ("use-c", "Use C#", 2, 20, 4),
            ("install-1", "Install", 2, 24, 3),
        ]
        self.assertEqual(outline(), everything)
        self.assertEqual(outline(max_level=2), [s for s in everything if s[2] <= 2])

    def test_read(self):
        lines = GUIDE.splitlines(keepends=True)
        for section, first, last in [
            ("install", 7, 19),
            ("On [Linux](https://example.com/linux)", 16, 19),
            ("#install-1", 24, 26),
            ("", 1, 26),
            (None, 1, 26),
        ]:
            with self.subTest(section=section):
                text = self.ask("read_document", document="guide.md", section=section)
                self.assertEqual(text, "".join(lines[first - 1 : last]))
        self.assertEqual(self.ask("read_document", document="notes/a.md"), "# A\nOne line.\n")
        self.write("empty.md", "")
        for from_line in [None, 1]:
            self.assertEqual(self.ask("read_document", document="empty.md", from_line=from_line), "")

    def test_a_section_found_is_the_section_read(self):
        """Headings that would share an anchor, or have none, still lead to their own text."""
        headings = ["Intro", "Intro", "Intro-1", "!!!", "Section", "???", "Intro"]
        self.write("same.md", "".join(f"# {name}\nword{at}\n" for at, name in enumerate(headings)))
        outline = self.ask("outline_document", document="same.md")
        found = [section["section"] for section in outline]
        self.assertEqual(
            found, ["intro", "intro-1", "intro-1-1", "section", "section-1", "section-2", "intro-2"]
        )
        for at, name in enumerate(headings):
            [hit] = self.ask("search_documents", query=f"word{at}")["hits"]
            self.assertEqual(hit["section"], found[at])
            text = self.ask("read_document", document="same.md", section=hit["section"])
            self.assertEqual(text, f"# {name}\nword{at}\n")

    def test_a_code_span_does_not_open_a_block(self):
        self.write("span.md", "# Intro\n\n```example```\n\n# Next\nmore\n\n~~~ `a`\n# code\n~~~\n# Last\n")
        outline = self.ask("outline_document", document="span.md")
        self.assertEqual([section["section"] for section in outline], ["intro", "next", "last"])
        self.assertIn("more", self.ask("read_document", document="span.md", section="next"))

    def test_read_in_parts(self):
        """The note after each part leads to the next one, and nothing is lost."""

        def parts(**arguments):
            line = None
            while True:
                text = self.ask("read_document", from_line=line, **arguments)
                part, _, note = text.partition("\n[This is lines ")
                yield part
                if not note:
                    return
                line = int(note.split("from_line ")[1].split(".")[0])

        install = "".join(GUIDE.splitlines(keepends=True)[6:19])
        found = list(parts(document="guide.md", section="install", max_lines=5))
        self.assertEqual([part.count("\n") for part in found], [5, 5, 3])
        self.assertEqual("".join(found), install)

        long = "# Long\n" + ("x" * 1500 + "\n") * 99
        self.write("long.md", long)
        found = list(parts(document="long.md"))
        self.assertEqual("".join(found), long)
        self.assertLess(max(map(len, found)), 42_000)

    def test_what_a_reader_can_get_wrong(self):
        self.assertIn("did you mean notes/a.md", self.refused("read_document", document="a.md"))
        read = lambda **more: self.refused("read_document", document="guide.md", **more)
        self.assertIn("did you mean install or install-1", read(section="inst"))
        self.assertEqual("from_line must be from 7 to 19 here", read(section="install", from_line=20))
        self.assertEqual("from_line must be from 7 to 19 here", read(section="install", from_line=6))
        self.assertEqual("$.max_lines must be at most 1000", read(max_lines=1001))
        self.assertIn('unknown member "lines"', read(lines=3))
        self.assertIn("words, phrase", self.refused("search_documents", query="a", match="regex"))
        self.assertIn("$.query must", self.refused("search_documents", query="  "))

    def test_search(self):
        def search(query, **arguments):
            found = self.ask("search_documents", query=query, **arguments)
            return [(hit["document"], hit["section"], hit["line"]) for hit in found["hits"]], found["total"]

        # A word in the heading counts for more than any in the text.
        linux, use = ("guide.md", "on-linux", 18), ("guide.md", "use-c", 20)
        self.assertEqual(search("PACKAGE use"), ([use, linux], 2))
        self.assertEqual(search("package use", limit=1), ([use], 2))
        # The line with the most words is the one to show.
        self.assertEqual(search("c# package it"), ([("guide.md", "use-c", 22)], 1))
        self.assertEqual(search("use the package", match="phrase"), ([linux], 1))
        self.assertEqual(search("the use package", match="phrase"), ([], 0))
        self.assertEqual(search("above"), ([("guide.md", "", 1)], 1))
        self.assertEqual(search("line"), ([("notes/a.md", "a", 2)], 1))
        self.assertEqual(search("line", document="guide.md"), ([], 0))
        # A subsection is a section of its own: these words are in "install" and below it.
        self.assertEqual(search("installer package"), ([], 0))

    def test_nothing_outside_the_folder_is_read(self):
        secret = self.outside / "secret.md"
        os.symlink(secret, self.folder / "link.md")
        os.symlink(self.outside, self.folder / "up")
        os.symlink("../secret.md", self.folder / "notes" / "relative.md")
        os.link(self.folder / "guide.md", self.folder / ".hidden.md")
        self.write(".git/x.md", "# Hidden")
        self.assertEqual(self.paths(), ["guide.md", "notes/a.md"])
        self.assertEqual(self.ask("search_documents", query="password")["total"], 0)
        for document in [
            "../secret.md",
            "notes/../../secret.md",
            str(secret),
            "link.md",
            "up/secret.md",
            "notes/relative.md",
            "../docs/guide.md",
            ".hidden.md",
            ".git/x.md",
            "",
            ".",
            "guide.md\0",
        ]:
            for tool, more in [
                ("read_document", {}),
                ("outline_document", {}),
                ("search_documents", {"query": "e"}),
            ]:
                with self.subTest(document=document, tool=tool):
                    self.assertIn("no document", self.refused(tool, document=document, **more))

    def test_a_link_to_the_folder_itself_is_followed(self):
        os.symlink(self.folder, self.outside / "link")
        self.folder = self.outside / "link"
        self.assertEqual(self.paths(), ["guide.md", "notes/a.md"])

    def test_text_that_json_cannot_hold(self):
        self.write("latin.md", "# Caf\xe9".encode("latin-1"))
        (Path(os.fsdecode(bytes(self.folder) + b"/caf\xe9.md"))).write_text("# Name")
        self.write("bom.md", "\ufeff# Gr\xfc\xdfe")
        self.assertEqual(self.paths(), ["bom.md", "guide.md", "notes/a.md"])
        self.assertIn("latin.md", run.log)
        self.assertIn("not UTF-8", self.refused("read_document", document="latin.md"))
        self.assertEqual(self.ask("list_documents")[0]["title"], "Gr\xfc\xdfe")

    def test_a_line_of_data_is_cut(self):
        self.write("data.md", "\u20ac" * 1000)
        text = self.ask("read_document", document="data.md")
        self.assertEqual(text, "\u20ac" * 666 + " [line cut here]\n")

    def test_what_the_owner_can_get_wrong(self):
        for arguments, code in [([], 2), ([self.outside / "missing"], 1), ([self.outside / "secret.md"], 1)]:
            done = subprocess.run([DOCS_SERVER, *arguments], capture_output=True, input=b"", timeout=10)
            self.assertEqual((done.returncode, done.stdout), (code, b""))
            self.assertTrue(done.stderr)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *sys.argv[3:]])
