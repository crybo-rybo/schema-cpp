"""Tests the built server as a client sees it: messages in, messages out.

usage: server_test.py <mcp-notes> <mcp-odd-tools> [unittest arguments]

Needs nothing but Python. sdk_client.py runs the server with the official MCP client.
"""

import json
import subprocess
import sys
import threading
import unittest

NOTES, ODD_TOOLS = sys.argv[1:3]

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


def call(name, arguments={}, id=1):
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
            (call("no such tool", id=6), -32602, 6),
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

        old, new = structured(legacy, [NOTES]), structured(modern, [NOTES])
        self.assertEqual(list(old), ["add_note", "find_notes"])
        self.assertEqual({schema["type"] for schema in old.values()}, {"object"})
        self.assertEqual(list(new), ["add_note", "find_notes", "list_labels"])
        self.assertEqual(new["list_labels"]["type"], "array")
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
        deep, after = modern([ODD_TOOLS], call("deep"), call("scalar", id=2))
        self.assertEqual((deep["id"], deep["error"]["code"]), (1, -32603))
        self.assertIn("256 deep", run.log)
        self.assertFalse(after["result"]["isError"])
        [deep] = legacy([ODD_TOOLS], call("deep"))
        self.assertEqual(deep["result"]["content"][0]["text"], "[" * 256 + "]" * 256)

    def test_a_large_answer(self):
        large, after = legacy([ODD_TOOLS], call("large"), call("scalar", id=2))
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


class Notebook(unittest.TestCase):
    """The tools of the example, as a model meets them."""

    def ask(self, *calls):
        """The results of the calls, in one session. Each is a name, with its arguments if any."""
        return [answer["result"] for answer in modern([NOTES], *(call(*each) for each in calls))]

    def test_a_schema_keeps_the_order_of_the_members(self):
        [listed] = legacy([NOTES], {"id": 1, "method": "tools/list"})
        schemas = {tool["name"]: tool["inputSchema"] for tool in listed["result"]["tools"]}
        self.assertEqual(
            list(schemas["add_note"]["properties"]), ["title", "text", "kind", "labels"]
        )
        self.assertEqual(schemas["add_note"]["required"], ["title", "text"])
        self.assertEqual(schemas["add_note"]["properties"]["kind"]["default"], "idea")

    def test_a_session(self):
        lamp = {"title": " Fix the lamp\n", "text": "Buy a bulb.\n\"E27\"", "kind": "task", "labels": ["home"]}
        results = self.ask(
            ("add_note", lamp),
            ("add_note", {"title": "Paint", "text": "Green", "labels": ["home", "color"]}),
            ("find_notes",),
            ("find_notes", {"text": "bulb"}),
            ("find_notes", {"kind": "idea", "text": None}),
            ("find_notes", {"limit": 1}),
            ("list_labels",),
            ("read_note", {"id": 1}),
            ("delete_note", {"id": 1}),
            ("find_notes", {"text": "bulb"}),
        )
        for result in results:
            self.assertFalse(result["isError"], result)
            if "structuredContent" in result:
                self.assertEqual(json.loads(result["content"][0]["text"]), result["structuredContent"])
        first = {"id": 1, "title": "Fix the lamp", "kind": "task"}
        second = {"id": 2, "title": "Paint", "kind": "idea"}
        self.assertEqual(
            [result.get("structuredContent", result["content"][0]["text"]) for result in results],
            [
                first,
                second,
                {"notes": [second, first], "total": 2},
                {"notes": [first], "total": 1},
                {"notes": [second], "total": 1},
                {"notes": [second], "total": 2},
                [{"label": "color", "notes": 1}, {"label": "home", "notes": 2}],
                lamp["text"],
                "{}",
                {"notes": [], "total": 0},
            ],
        )

    def test_what_a_model_can_get_wrong(self):
        for name, arguments, reason in [
            ("add_note", {"title": "  ", "text": ""}, "$.title must have at least 1 character"),
            ("add_note", {"title": "a", "text": "", "kind": "todo"}, "$.kind must be one of: idea, task, reference"),
            ("find_notes", {"limit": -1}, "$.limit must be at least 1"),
            ("find_notes", {"query": "a"}, 'unknown member "query"'),
            ("read_note", {}, "$.id is a required member"),
            ("read_note", {"id": 7}, "there is no note 7; find_notes lists those there are"),
            ("delete_note", {"id": 7}, "there is no note 7; find_notes lists those there are"),
        ]:
            with self.subTest(name=name, arguments=arguments):
                [result] = self.ask((name, arguments))
                self.assertTrue(result["isError"], result)
                self.assertIn(reason, result["content"][0]["text"])


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0], *sys.argv[3:]])
