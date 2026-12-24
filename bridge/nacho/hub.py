"""Tracks every agent, routes requests to the device and answers back. Knows nothing about providers."""
from __future__ import annotations

import asyncio
import itertools
import logging
import os
import time
from typing import Any, Dict, List, Optional

from . import start
from .agents import AGENTS, Event, Reply
from .text import base, friendly, readable

log = logging.getLogger("nacho")
HIDE_AFTER = 3 * 3600     # idle this long: off the sill until it does something again


class Session:
    def __init__(self, agent, sid, cwd, name, variant):
        self.agent, self.sid, self.cwd, self.name, self.variant = agent, sid, cwd, name, variant
        self.id = "%s:%s" % (agent.name, sid)
        self.state, self.act, self.msg = "idle", "", ""
        self.full = ""                       # its last reply, kept in memory only
        self.since = self.touched = time.time()
        self.helpers = set()
        self.waiter: Optional[asyncio.Future] = None
        self.inbox: List[str] = []
        self.pid, self.pid_seen = 0, 0
        self.ended, self.skip = "", 0.0      # the reply its last Stop came with; when to disregard the next Stop

    def set(self, state):
        if state != self.state:
            self.state, self.since = state, time.time()

    @property
    def reachable(self):
        return self.state in ("work", "ask") or self.waiter is not None


class Pending:
    """A request waiting for the person: one yes/no, or a few questions in a row."""
    def __init__(self, pid, session, payload, event, fut):
        self.id, self.session, self.payload, self.event, self.fut = pid, session, payload, event, fut
        self.step, self.answers = 0, {}

    @property
    def wire_id(self):
        return "%s.%d" % (self.id, self.step)

    def wire(self):
        a = self.event.ask
        m = {"t": "ask", "id": self.wire_id, "ag": self.session.id, "title": a.title, "ok": a.answerable}
        if a.questions:
            q = a.questions[self.step]
            m.update(kind="choice", body=q.text, opts=q.options, multi=q.multi, i=self.step + 1, of=len(a.questions))
        else:
            m.update(kind="approve", body=a.body, cut=a.cut)
        return m


class Hub:
    def __init__(self, voice=None):
        self.sessions: Dict[str, Session] = {}
        self.pending: List[Pending] = []
        self.link = None                     # set by the link manager: has .send(dict) and .kind
        self.voice = voice
        self.device: Dict[str, Any] = {}
        self.starting: Dict[str, str] = {}   # agents opened from the device that haven't reported yet
        self._ids = itertools.count(int(time.time()) % 100000)
        self._dirty = asyncio.Event()
        self._rec: Optional[bytearray] = None
        self._rec_id = 0

    # ---------------------------------------------------------------- hooks

    async def on_hook(self, reader, writer):
        """One connection per hook process. If it closes early, the agent stopped waiting."""
        import json
        async def say(o):
            writer.write(json.dumps(o).encode() + b"\n")
            await writer.drain()
        try:
            line = await asyncio.wait_for(reader.readline(), 5)
            m = json.loads(line)
            if "ctl" in m:
                await say(await self.control(m))
                return
            agent = AGENTS.get(m.get("provider"))
            if not agent:
                await say({})
                return
            fut = self.handle(agent, m)
            if isinstance(fut, Reply):
                await say(fut.wire())
                return
            await say({"hold": True})
            gone = asyncio.ensure_future(reader.read())   # resolves when the hook process dies
            await asyncio.wait({fut, gone}, return_when=asyncio.FIRST_COMPLETED)
            if fut.done():
                gone.cancel()
                await say(fut.result().wire())
            else:
                self.abandoned(fut)
        except (OSError, ValueError, asyncio.TimeoutError, asyncio.IncompleteReadError):
            pass
        finally:
            writer.close()

    def _session(self, agent, e: Event) -> Session:
        key = "%s:%s" % (agent.name, e.session)
        s = self.sessions.get(key)
        if not s:
            names = {x.name for x in self.sessions.values()}
            name = stem = base(e.cwd) if e.cwd else agent.label
            n = 2
            while name in names:
                name, n = "%s %d" % (stem, n), n + 1
            used = {x.variant for x in self.sessions.values() if x.agent is agent}
            variant = next((v for v in range(6) if v not in used), len(self.sessions) % 6)
            s = self.sessions[key] = Session(agent, e.session, e.cwd, name, variant)
        return s

    def handle(self, agent, m):
        """Returns a Reply, or a Future of one if a person has to decide."""
        p = m.get("payload") or {}
        e = agent.parse(p)
        if e.kind == "ignore" or not e.session:
            return Reply()
        if m.get("wait"):
            return self._wait(agent, e)
        if e.kind == "end":
            s = self.sessions.pop("%s:%s" % (agent.name, e.session), None)
            if s:
                self._drop(s)
            self.changed()
            return Reply()
        s = self._session(agent, e)
        s.touched = time.time()
        pid = m.get("pid") or 0
        s.pid_seen = s.pid_seen + 1 if pid == s.pid else 0
        s.pid = pid
        if self.starting.pop(m.get("start"), None):   # the one just asked for: show it
            self.send(self.state())
            self.send({"t": "focus", "ag": s.id})

        if e.kind == "ask":
            return self._ask(s, m, e)
        if e.kind == "helper_start":
            s.helpers.add(e.helper)
        elif e.kind == "helper_end":
            s.helpers.discard(e.helper)
        elif e.kind == "start":
            pass
        elif e.kind == "prompt":
            self._clear(s)
            self._release(s)
            s.act = ""
            s.set("work")
        elif e.kind in ("tool", "tool_end", "tool_fail"):
            self._settled(s, e)
            if e.kind == "tool" and not e.helper:
                s.act = e.text
            if not self._asking(s):
                s.set("work")
        elif e.kind == "done":
            self._clear(s)
            s.msg, s.full = e.text, e.full or s.full
            s.ended, skip, s.skip = e.full, s.skip, 0.0
            if (s.inbox and agent.can_wake) or time.time() - skip < 2:
                s.set("work")          # not finished: a message is about to start another turn
            elif e.working_helpers:
                s.act = "Helpers are still working"
                s.set("work")
            else:
                s.helpers.clear()
                s.set("done")
        elif e.kind == "fail":
            self._clear(s)
            s.msg, s.full = e.text, e.full or s.full
            s.set("fail")
        elif e.kind == "stopped":
            self._clear(s)
            s.helpers.clear()
            s.set("idle")

        reply = Reply()
        if s.inbox:
            told = agent.tell(p, "\n\n".join(s.inbox))
            if told:
                s.inbox.clear()
                s.act = "Reading your message"
                s.set("work")
                self.note("%s got it" % s.name)
                reply = told
        self.changed()
        return reply

    # ---------------------------------------------------------------- requests

    def _asking(self, s):
        return any(q.session is s for q in self.pending)

    def _ask(self, s, m, e):
        headless = m.get("entry") == "sdk-cli"
        if not self.link and (headless or not s.agent.prompt_shows_during_hook):
            return Reply()       # nobody to ask, and waiting would block the agent
        s.set("ask")
        self.changed()
        fut = asyncio.get_event_loop().create_future()
        q = Pending(next(self._ids), s, m["payload"], e, fut)
        self.pending.append(q)
        self.send(q.wire())
        hold = getattr(s.agent, "HOLD", None) or (600 if headless else None)
        if not e.ask.answerable:
            return Reply()       # shown for information; cleared by the agent's next event
        if hold:
            asyncio.get_event_loop().call_later(hold, lambda: self._finish(q, Reply()))
        return fut

    def _finish(self, q, reply):
        if q in self.pending:
            self.pending.remove(q)
            self.send({"t": "unask", "id": q.wire_id})
            if q.session.state == "ask" and not self._asking(q.session):
                q.session.set("work")
            self.changed()
        if not q.fut.done():
            q.fut.set_result(reply)

    def _clear(self, s):
        for q in [q for q in self.pending if q.session is s]:
            self._finish(q, Reply())

    def _settled(self, s, e):
        """The agent moved on, so the request was answered on the Mac."""
        for q in [q for q in self.pending if q.session is s]:
            same = q.event.tool == e.tool and q.event.tool_input == e.tool_input and e.kind != "tool"
            if same or not q.event.ask.answerable:
                self._finish(q, Reply())

    def abandoned(self, fut):
        for q in list(self.pending):
            if q.fut is fut:
                self._finish(q, Reply())
        for s in self.sessions.values():
            if s.waiter is fut:
                s.waiter = None
                self.changed()

    def _answered(self, m):
        q = next((q for q in self.pending if q.wire_id == str(m.get("id"))), None)
        if not q:
            self.note("That was already answered", False)
            return
        agent, a = q.session.agent, q.event.ask
        if not a.questions:
            if m.get("v") == "allow":
                if a.cut:
                    return        # the device should never offer this; don't trust it if it does
                reply = agent.allow(q.payload)
            else:
                why = str(m.get("text") or "").strip()[:2000]
                if why:
                    q.session.inbox.append("About the request I just declined (%s): %s" % (a.body.strip()[:200], why))
                reply = agent.deny(q.payload, bool(why))
        else:
            quest = a.questions[q.step]
            if m.get("text"):
                value = str(m["text"])
            else:
                picks = [i for i in m.get("pick", []) if isinstance(i, int) and 0 <= i < len(quest.labels)]
                if not picks:
                    return
                value = ", ".join(quest.labels[i] for i in picks)
            q.answers[quest.key] = value
            if q.step + 1 < len(a.questions):
                q.step += 1
                self.send(q.wire())
                return
            reply = agent.answer(q.payload, q.answers)
        self.pending.remove(q)
        if not self._asking(q.session):
            q.session.set("work")
        self.changed()
        if not q.fut.done():
            q.fut.set_result(reply)

    # ---------------------------------------------------------------- messages to agents

    def _wait(self, agent, e):
        """A background hook that lingers so an idle agent can be woken."""
        s = self._session(agent, e)
        self._release(s)
        if s.inbox:
            text = "\n\n".join(s.inbox)
            s.inbox.clear()
            if s.ended != e.full:      # this Stop runs two hooks at once and the other is still to come
                s.skip = time.time()
            s.act = "Reading your message"
            s.set("work")
            self.note("%s got it" % s.name)
            self.changed()
            return agent.wake(text)
        s.waiter = asyncio.get_event_loop().create_future()
        self.changed()
        return s.waiter

    def _release(self, s):
        if s.waiter and not s.waiter.done():
            s.waiter.set_result(Reply())
        s.waiter = None

    def _say(self, m):
        s = self.sessions.get(str(m.get("ag")))
        text = str(m.get("text") or "").strip()[:2000]
        if not s or not text:
            self.note("That agent has gone", False)
        elif s.state in ("work", "ask"):
            s.inbox.append(text)
            self.note("Queued for " + s.name)
        elif s.waiter and not s.waiter.done():
            s.waiter.set_result(s.agent.wake(text))
            s.waiter = None
            s.act = "Reading your message"
            s.set("work")
            self.note("Sent to " + s.name)
            self.changed()
        else:
            self.note("Can't reach it while it's idle", False)

    async def _start(self, m, patience=30):
        try:
            name, token = await start.launch(m.get("p"), m.get("dir"), str(m.get("text") or "").strip()[:2000])
        except (OSError, ValueError) as e:
            log.info("Couldn't start an agent: %s", e)
            self.note(str(e) if isinstance(e, ValueError) else "Couldn't open Terminal", False)
            return
        log.info("Opened a new agent in %s", name)
        self.starting[token] = name
        self.note("Opening " + name)
        await asyncio.sleep(patience)
        if self.starting.pop(token, None):
            self.note("Check %s on your Mac" % name, False)

    # ---------------------------------------------------------------- device

    def send(self, o):
        if self.link:
            self.link.send(o)

    def note(self, text, ok=True):
        self.send({"t": "note", "text": friendly(text), "ok": ok})

    def changed(self):
        self._dirty.set()

    def state(self):
        now = time.time()
        rows = [s for s in self.sessions.values() if s.state in ("work", "ask") or now - s.touched < HIDE_AFTER]
        return {"t": "state", "now": int(now), "tz": time.localtime().tm_gmtoff, "agents": [
            {"id": s.id, "p": s.agent.name, "n": s.name, "s": s.state, "a": s.act[:90], "m": s.msg[:120], "v": s.variant,
             "k": len(s.helpers), "r": int(bool(s.full)), "say": 2 if s.reachable else 0, "age": int(now - s.since)} for s in rows[:12]]}

    def attached(self, link):
        self.link = link
        log.info("Device connected over %s", link.kind)
        self.send(self.state())
        for q in self.pending:
            self.send(q.wire())

    def detached(self, link):
        if self.link is link:
            self.link, self._rec = None, None
            log.info("Device disconnected")
            for q in list(self.pending):   # don't leave a blocked agent waiting on a device that left
                if not q.session.agent.prompt_shows_during_hook:
                    self._finish(q, Reply())

    def on_device(self, m):
        t = m.get("t")
        if t == "answer":
            self._answered(m)
        elif t == "say":
            self._say(m)
        elif t == "dirs":
            self.send(start.offer())
        elif t == "start":
            asyncio.ensure_future(self._start(m))
        elif t == "read":
            s = self.sessions.get(str(m.get("ag")))
            self.send({"t": "text", "ag": m.get("ag"), "body": readable(s.full) if s else ""})
        elif t == "bat":
            self.device.update(battery=m.get("pct"), frame_ms=m.get("frame_ms"), heap=m.get("heap"))
        elif t == "rec":
            self._record(m)
        elif t == "pcm" and self._rec is not None:
            import base64
            if len(self._rec) < 16000 * 2 * 65:
                self._rec += base64.b64decode(m.get("d") or "")

    def _record(self, m):
        what, rid = m.get("s"), m.get("id", 0)
        if what == "start":
            self._rec, self._rec_id = bytearray(), rid
            if self.voice:
                self.voice.warm()
        elif what == "cancel":
            self._rec = None
        elif what == "stop" and self._rec is not None:
            pcm, self._rec = bytes(self._rec), None
            asyncio.ensure_future(self._transcribe(pcm, rid))

    async def _transcribe(self, pcm, rid):
        try:
            if not self.voice:
                raise RuntimeError("Voice is off")
            names = sorted({s.name for s in self.sessions.values()})
            text = await self.voice.transcribe(pcm, names)
            self.send({"t": "heard", "id": rid, "text": friendly(text)} if text else {"t": "heard", "id": rid, "err": "Didn't catch that"})
        except Exception as e:  # noqa: BLE001 - whatever broke, the person holding the device should hear about it
            log.exception("Transcription failed")
            self.send({"t": "heard", "id": rid, "err": friendly(str(e))[:60] or "Transcription failed"})

    # ---------------------------------------------------------------- upkeep

    def _drop(self, s):
        self._clear(s)
        self._release(s)

    async def upkeep(self):
        last = 0.0
        while True:
            try:
                await asyncio.wait_for(self._dirty.wait(), 5)
                await asyncio.sleep(.06)   # fold bursts of hooks into one update
            except asyncio.TimeoutError:
                pass
            self._dirty.clear()
            if time.time() - last > 10:
                last = time.time()
                for key, s in list(self.sessions.items()):
                    if s.pid_seen >= 1 and not alive(s.pid):   # the terminal was closed on it
                        self._drop(self.sessions.pop(key))
            self.send(self.state())

    async def control(self, m):
        c = m["ctl"]
        if c == "status":
            return {"ok": True, "link": self.link.kind if self.link else None, "device": self.device,
                    "agents": self.state()["agents"], "pending": len(self.pending)}
        if self.links:
            return await self.links.control(m)
        return {"ok": False, "error": "unknown command"}

    links = None


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
