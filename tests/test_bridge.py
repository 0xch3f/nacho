"""Offline tests: adapters, request flow, encrypted link.

    .venv/bin/python -m unittest discover -s tests
"""
import asyncio
import hashlib
import hmac
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

ROOT = os.path.realpath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, ROOT + "/bridge")
from cryptography.hazmat.primitives.ciphers.aead import AESGCM  # noqa: E402

from nacho import links, start, text  # noqa: E402
from nacho.agents import AGENTS, Reply  # noqa: E402
from nacho.hub import Hub  # noqa: E402


class FakeLink:
    kind = "fake"

    def __init__(self):
        self.sent = []

    def send(self, o):
        self.sent.append(o)

    def last(self, t):
        return next((o for o in reversed(self.sent) if o["t"] == t), None)


def out(r):
    return json.loads(r.out)["hookSpecificOutput"]


class Flow(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.h, self.l = Hub(), FakeLink()

    def attach(self):
        self.h.attached(self.l)

    def fire(self, provider, name, entry="cli", **k):
        p = dict({"session_id": "s1", "cwd": "/x/blog", "hook_event_name": name}, **k)
        return self.h.handle(AGENTS[provider], {"provider": provider, "payload": p, "pid": os.getpid(), "entry": entry})

    def request(self, provider="claude", command="ls", **k):
        return self.fire(provider, "PermissionRequest", tool_name="Bash", tool_input={"command": command}, **k)

    def answer(self, **k):
        self.h.on_device(dict({"t": "answer", "id": self.l.last("ask")["id"]}, **k))

    async def test_codex_approval_uses_only_supported_fields(self):
        self.attach()
        f = self.request("codex")
        self.answer(v="allow")
        self.assertEqual(out(await f)["decision"], {"behavior": "allow"})

    async def test_codex_is_never_blocked_without_a_device(self):
        self.assertIsInstance(self.request("codex"), Reply)

    async def test_codex_is_released_when_the_device_leaves(self):
        self.attach()
        f = self.request("codex")
        self.h.detached(self.l)
        self.assertEqual((await asyncio.wait_for(f, 1)).out, "")

    async def test_headless_claude_is_not_blocked_without_a_device(self):
        self.assertIsInstance(self.request(entry="sdk-cli"), Reply)

    async def test_interactive_claude_request_survives_a_reconnect(self):
        f = self.request()
        self.attach()
        self.answer(v="deny")
        self.assertEqual(out(await f)["decision"]["behavior"], "deny")

    async def test_reason_for_denying_arrives_as_a_message_not_in_the_tool_result(self):
        self.attach()
        f = self.request()
        self.answer(text="use peach")
        self.assertNotIn("peach", (await f).out)
        self.fire("claude", "Stop", last_assistant_message="Waiting")
        self.assertEqual(self.h.state()["agents"][0]["s"], "work")
        r = self.h.handle(AGENTS["claude"], {"wait": True, "payload": {"session_id": "s1", "cwd": "/x", "hook_event_name": "Stop"}})
        self.assertEqual(r.code, 2)
        self.assertIn("use peach", r.err)

    async def test_reason_for_denying_codex_continues_the_turn(self):
        self.attach()
        f = self.request("codex")
        self.answer(text="use peach")
        await f
        self.assertIn("use peach", json.loads(self.fire("codex", "Stop").out)["reason"])

    async def test_gemini_requests_are_shown_but_not_answered(self):
        self.attach()
        r = self.fire("gemini", "Notification", notification_type="ToolPermission", message="Allow shell?", details={"command": "ls"})
        self.assertIsInstance(r, Reply)
        a = self.l.last("ask")
        self.assertFalse(a["ok"])
        self.fire("gemini", "AfterTool", tool_name="run_shell_command")
        self.assertEqual(self.l.last("unask")["id"], a["id"])

    async def test_several_questions_multi_select_and_free_text(self):
        self.attach()
        qs = [{"question": "A?", "options": [{"label": "x (Recommended)"}, {"label": "y"}], "multiSelect": True},
              {"question": "B?", "options": [{"label": "z"}]}]
        f = self.fire("claude", "PermissionRequest", tool_name="AskUserQuestion", tool_input={"questions": qs})
        a = self.l.last("ask")
        self.assertEqual((a["opts"][0], a["of"]), (["x", "Recommended. "], 2))
        self.answer(pick=[0, 1])
        self.assertNotEqual(a["id"], self.l.last("ask")["id"])
        self.answer(text="neither")
        self.assertEqual(out(await f)["decision"]["updatedInput"]["answers"], {"A?": "x (Recommended), y", "B?": "neither"})

    async def test_parallel_tool_does_not_clear_someone_elses_request(self):
        self.attach()
        f = self.request(command="a")
        self.fire("claude", "PostToolUse", tool_name="Read", tool_input={"file_path": "/q"})
        self.assertFalse(f.done())
        self.fire("claude", "PostToolUse", tool_name="Bash", tool_input={"command": "a"})
        self.assertTrue(f.done())

    async def test_overlong_command_cannot_be_approved_even_if_asked(self):
        self.attach()
        f = self.request(command="x" * 5000)
        self.assertTrue(self.l.last("ask")["cut"])
        self.answer(v="allow")
        self.assertFalse(f.done())
        self.answer(v="deny")
        self.assertEqual(out(await f)["decision"]["behavior"], "deny")

    async def test_stale_answer_goes_nowhere(self):
        self.attach()
        f = self.request()
        self.h.on_device({"t": "answer", "id": "999.0", "v": "allow"})
        self.assertFalse(f.done())

    async def test_messages_skip_helpers_and_reach_the_main_agent(self):
        self.attach()
        self.fire("claude", "UserPromptSubmit")
        self.h.on_device({"t": "say", "ag": self.h.state()["agents"][0]["id"], "text": "hi"})
        self.assertEqual(self.fire("claude", "PostToolUse", tool_name="Read", agent_id="sub").out, "")
        self.assertIn("hi", out(self.fire("claude", "PostToolUse", tool_name="Read"))["additionalContext"])

    async def test_idle_codex_is_reported_unreachable(self):
        self.attach()
        self.fire("codex", "Stop", last_assistant_message="ok")
        a = self.h.state()["agents"][0]
        self.assertEqual(a["say"], 0)
        self.h.on_device({"t": "say", "ag": a["id"], "text": "hi"})
        self.assertFalse(self.l.last("note")["ok"])


    def wait_hook(self, said):
        return self.h.handle(AGENTS["claude"], {"wait": True, "payload": {
            "session_id": "s1", "cwd": "/x/blog", "hook_event_name": "Stop", "last_assistant_message": said}})

    def shown(self):
        return self.h.state()["agents"][0]["s"]

    def say(self, words):
        self.h.on_device({"t": "say", "ag": self.h.state()["agents"][0]["id"], "text": words})

    async def test_a_quick_answer_still_counts_as_finished(self):
        self.attach()
        self.fire("claude", "Stop", last_assistant_message="One")
        w = self.wait_hook("One")
        self.say("hi")
        self.assertIn("hi", (await w).err)
        self.assertEqual(self.shown(), "work")
        self.fire("claude", "Stop", last_assistant_message="Two")
        self.assertEqual(self.shown(), "done")

    async def test_queued_message_keeps_it_working_whichever_stop_hook_is_first(self):
        self.attach()
        for wait_first in (False, True):
            for turn in ("a", "b"):              # twice, so nothing is left over from the turn before
                said = "%s %s" % (turn, wait_first)
                self.fire("claude", "UserPromptSubmit")
                self.say("next")
                hooks = [lambda: self.fire("claude", "Stop", last_assistant_message=said), lambda: self.wait_hook(said)]
                got = [f() for f in (reversed(hooks) if wait_first else hooks)]
                self.assertIn("next", got[0 if wait_first else 1].err)
                self.assertEqual(self.shown(), "work", said)
                self.fire("claude", "Stop", last_assistant_message=said + " answered")
                self.assertEqual(self.shown(), "done", said)
                self.wait_hook(said + " answered")

    async def test_whole_reply_can_be_read(self):
        self.attach()
        self.h.on_device({"t": "read", "ag": "claude:nobody"})
        self.assertEqual(self.l.last("text")["body"], "")
        self.fire("claude", "Stop", last_assistant_message="**Done.**\n\nAnd `x_y_z` too.")
        a = self.h.state()["agents"][0]
        self.assertEqual((a["m"], a["r"]), ("Done.", 1))
        self.fire("claude", "UserPromptSubmit")      # still there while it works on the next thing
        self.h.on_device({"t": "read", "ag": a["id"]})
        self.assertEqual(self.l.last("text"), {"t": "text", "ag": a["id"], "body": "Done.\n\nAnd x_y_z too."})


class Words(unittest.TestCase):
    def test_tables_become_lists(self):
        self.assertEqual(text.readable("| K | V |\n|---|:-:|\n| `a` | **b** |"), "- a: b")
        self.assertEqual(text.readable("|A|B|C|\n|-|-|-|\n|x|1||"), "- x\n  B: 1")

    def test_code_is_marked_and_shortened(self):
        self.assertEqual(text.readable("See:\n```py\n  a **b**\n    c\n```\nok"), "See:\n\ta **b**\n\t  c\nok")
        got = text.readable("```\n" + "x\n" * 40 + "```")
        self.assertIn("[26 more lines on your Mac]", got)
        self.assertEqual(got.count("\tx"), 14)
        self.assertEqual(text.readable("```\nnever closed"), "\tnever closed")

    def test_long_replies_say_they_were_cut(self):
        got = text.readable("word " * 5000)
        self.assertTrue(len(got) < text.PAGE + 60 and got.endswith("[The rest is on your Mac]"))

    def test_odd_markdown_is_harmless(self):
        for s in (None, "", "|", "|a|\n|", "```", "**", "* ", "#", "| a |\n|---|\n| \\| |", "[x]("):
            text.readable(s)
        self.assertEqual(text.readable("2 * 3 * 4, __init__.py, `**`"), "2 * 3 * 4, __init__.py, **")

    def test_hidden_characters_are_spelled_out(self):
        self.assertEqual(text.exact("ls\u202e\x1b[8m"), "ls\\u{202e}\\u{1b}[8m")

    def test_headline(self):
        self.assertEqual(text.headline("## **Done.** All [good](http://x) now\nmore"), "Done.")

    def test_mcp_name(self):
        self.assertEqual(text.describe("mcp__github__get_issue", {"n": 1})[0], "Use github?")

    def test_hook_is_silent_without_a_bridge(self):
        with tempfile.TemporaryDirectory() as d:
            r = subprocess.run([sys.executable, "-I", "-S", ROOT + "/bridge/hook.py", "claude"], input="{}",
                               capture_output=True, text=True, env={"NACHO_HOME": d})
        self.assertEqual((r.returncode, r.stdout, r.stderr), (0, "", ""))


class Radio(unittest.IsolatedAsyncioTestCase):
    """Plays the firmware's half of the Wi-Fi link, written from net.cpp rather than from links.py."""

    async def serve(self, key, reply):
        self.open = []

        async def device(r, w):
            self.open.append((r, w))             # keep the line open, as the real one does
            mine = os.urandom(16)
            w.write(mine)
            theirs = await r.readexactly(16)

            def k(label):
                return AESGCM(hmac.new(key, label + mine + theirs, hashlib.sha256).digest())
            first = (0).to_bytes(12, "big")
            try:
                n = struct.unpack(">H", await r.readexactly(2))[0]
                got = k(b"m2d").decrypt(first, await r.readexactly(n), None)
            except Exception:
                w.close()
                return
            assert got == b'{"t":"hi"}\n'
            c = k(b"d2m").encrypt(first, reply, None)
            w.write(struct.pack(">H", len(c)) + c)
        return await asyncio.start_server(device, "127.0.0.1", 0)

    async def adopt(self, device_key, mac_key):
        srv = await self.serve(device_key, b'{"t":"hello","app":"nacho","id":"q"}\n')
        links.PORT = srv.sockets[0].getsockname()[1]
        h = Hub()
        m = links.Links(h)
        try:
            return await m._adopt(await links.WifiLink.connect(m, "127.0.0.1", mac_key)), h
        finally:
            srv.close()

    async def test_right_key(self):
        ok, h = await self.adopt(b"k" * 32, b"k" * 32)
        self.assertTrue(ok)
        self.assertEqual(h.link.kind, "wifi")
        h.link.close()

    async def test_wrong_key(self):
        ok, h = await self.adopt(b"k" * 32, b"z" * 32)
        self.assertFalse(ok)
        self.assertIsNone(h.link)

    async def test_moved_buddy_is_found(self):
        key = b"k" * 32
        srv = await self.serve(key, b'{"t":"hello","app":"nacho","id":"q"}\n')
        links.PORT = srv.sockets[0].getsockname()[1]
        h = Hub()
        m = links.Links(h)
        m.cfg, saved = {"key": key.hex(), "ip": "127.0.0.9", "host": "nowhere.invalid"}, []
        n = os.urandom(16)
        good = b"NACHO1" + n + hmac.new(key, b"bcn" + n, hashlib.sha256).digest()
        with unittest.mock.patch.object(links.config, "save", lambda c: saved.append(dict(c))):
            for bad in (b"", good[:-1], good[:-1] + bytes([good[-1] ^ 1]), b"NACHO1" + n + hmac.new(b"z" * 32, b"bcn" + n, hashlib.sha256).digest()):
                m.on_beacon(bad, "10.0.0.66")
                self.assertIsNone(m.heard)
            m.on_beacon(good, "127.0.0.1")
            self.assertTrue(m.wake.is_set())
            self.assertEqual(saved, [])          # nothing is kept until it has proved itself
            await m._try_wifi()
        self.assertEqual((h.link.kind, m.cfg["ip"], len(saved)), ("wifi", "127.0.0.1", 1))
        m.on_beacon(good, "127.0.0.1")           # healthy link: left alone
        self.assertIsNotNone(m.active)
        m.active.last -= 9
        m.on_beacon(good, "127.0.0.1")           # silent link: replaced
        self.assertIsNone(m.active)
        srv.close()


class Starting(unittest.IsolatedAsyncioTestCase):
    """`open` is replaced by a shell, and the agent by a script that prints what it was given."""

    async def asyncSetUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.dir = os.path.join(self.d.name, "it's $(touch oops) dir")
        os.makedirs(self.dir)
        self.log = os.path.join(self.d.name, "log")
        fake = os.path.join(self.d.name, "claude")
        with open(fake, "w") as f:
            f.write('#!/bin/sh\n{ pwd; echo "$NACHO_START"; echo $#; printf "%%s" "$1"; } > "%s"\n' % self.log)
        os.chmod(fake, 0o700)
        a = AGENTS["claude"]
        for p in (unittest.mock.patch.object(start, "PATH", self.d.name), unittest.mock.patch.object(start.config, "HOME", self.d.name),
                  unittest.mock.patch.object(start.config, "load", lambda: {}), unittest.mock.patch.object(a, "connected", lambda: True),
                  unittest.mock.patch.object(a, "folders", lambda: [self.dir, "/not/there"]), unittest.mock.patch.dict(os.environ, {"NACHO_OPEN": "/bin/zsh -f"})):
            p.start()
            self.addCleanup(p.stop)
        self.addCleanup(self.d.cleanup)
        self.h, self.l = Hub(), FakeLink()
        self.h.attached(self.l)

    async def go(self, text, **k):
        self.h.on_device({"t": "dirs"})
        o = self.l.last("dirs")
        self.assertEqual([x[1] for x in o["list"]], ["it's $(touch oops) dir"])
        await self.h._start(dict({"p": "claude", "dir": o["list"][0][0], "text": text}, **k), .01)

    async def test_words_arrive_exactly_and_run_nothing(self):
        words = "--help it's \"$(touch oops)\" `touch oops`; rm x\nupdate \\ !! é"
        await self.go(words)
        with open(self.log) as f:
            where, token, n, got = f.read().split("\n", 3)
        self.assertEqual((os.path.realpath(where), n, got), (os.path.realpath(self.dir), "1", " " + words))
        self.assertEqual(len(token), 16)
        self.assertEqual(sorted(os.listdir(self.dir)), [])
        self.assertEqual([f for f in os.listdir(self.d.name) if f.startswith("start-")], [])

    async def test_no_task_means_no_argument(self):
        await self.go("  ")
        with open(self.log) as f:
            self.assertEqual(f.read().split("\n")[2], "0")

    async def test_only_offered_folders(self):
        for bad in ({"dir": "/etc"}, {"dir": "../.."}, {"dir": None}, {"p": "rm"}):
            await self.go("x", **bad)
            self.assertFalse(self.l.last("note")["ok"])
        self.assertFalse(os.path.exists(self.log))

    async def test_new_agent_is_shown_once_and_a_silent_one_is_reported(self):
        t = asyncio.ensure_future(self.h._start({"p": "claude", "dir": next(iter(start.folders())), "text": "x"}, 1))
        while not self.h.starting:
            await asyncio.sleep(.01)
        m = {"payload": {"session_id": "n", "cwd": self.dir, "hook_event_name": "SessionStart"}, "start": next(iter(self.h.starting))}
        self.h.handle(AGENTS["claude"], m)
        self.h.handle(AGENTS["claude"], m)
        self.assertEqual([o for o in self.l.sent if o["t"] == "focus"], [{"t": "focus", "ag": "claude:n"}])
        await t
        self.assertTrue(self.l.last("note")["ok"])
        await self.go("x")
        self.assertIn("on your Mac", self.l.last("note")["text"])


class Updates(unittest.IsolatedAsyncioTestCase):
    """Plays the device's half of an update, written from ota.cpp."""

    class Device:
        kind = "wifi"

        def __init__(self, m, damage=False, vanish=False):
            self.m, self.damage, self.vanish, self.got, self.meta, self.closed = m, damage, vanish, b"", None, False

        def send(self, o):
            import base64
            if o["t"] != "fw" or (self.vanish and len(self.got) > 9000):
                return
            if "size" in o:
                self.meta = o
                r = {"at": 0}
            else:
                assert o["at"] == len(self.got), "out of order"
                self.got += base64.b64decode(o["d"])
                r = {"at": len(self.got)}
                if len(self.got) == self.meta["size"]:
                    data = self.got[:-1] + b"!" if self.damage else self.got
                    r = {"done": True} if hashlib.sha256(data).hexdigest() == self.meta["sha"] else {"err": "It got damaged on the way"}
            asyncio.get_event_loop().call_soon(self.m.received, self, dict(r, t="fw"))

        def close(self):
            self.closed = True
            self.m.active = None

    async def go(self, comes_back_as="new", build="old", image=None, lingers=False, **k):
        image = image or b"\xe9" + bytes(11) + b"\x09\x00" + os.urandom(40000)
        h = Hub()
        m = links.Links(h)
        m.active = d = self.Device(m, **k)
        h.device = {"build": build}

        async def restart():
            while not d.closed:
                await asyncio.sleep(.01)
            if lingers:                              # still the old one: it hadn't restarted yet
                h.device = {"build": "old", "up": 90000}
                m.active = late = self.Device(m)
                while not late.closed:
                    await asyncio.sleep(.01)
            h.device = {"fw": "9", "up": 100, "build": image[-32:].hex()[:12] if comes_back_as == "new" else "old"}
            m.active = self.Device(m)
        with tempfile.NamedTemporaryFile() as f:
            f.write(image)
            f.flush()
            t = asyncio.ensure_future(restart())
            r = await m.update(f.name, 3)
            t.cancel()
        self.assertIsNone(m.updating)
        return r, d, image

    async def test_arrives_whole(self):
        r, d, image = await self.go()
        self.assertEqual((r, d.got), ({"ok": True, "fw": "9"}, image))

    async def test_a_leftover_connection_is_not_mistaken_for_a_failure(self):
        self.assertTrue((await self.go(lingers=True))[0]["ok"])

    async def test_damage_is_reported(self):
        self.assertIn("damaged", (await self.go(damage=True))[0]["error"])

    async def test_falling_back_is_reported(self):
        self.assertIn("went back", (await self.go(comes_back_as="old"))[0]["error"])

    async def test_losing_the_link_is_reported(self):
        t = asyncio.ensure_future(self.go(vanish=True))
        await asyncio.sleep(.3)
        self.assertFalse(t.done())
        t.cancel()

    async def test_only_our_firmware_goes_out(self):
        r, d, _ = await self.go(image=b"\xe9" + bytes(11) + b"\x00\x00" + bytes(9000))
        self.assertFalse(r["ok"])
        self.assertIsNone(d.meta)

    async def test_old_versions_need_the_cable(self):
        self.assertIn("cable", (await self.go(build=None))[0]["error"])


if __name__ == "__main__":
    unittest.main()
