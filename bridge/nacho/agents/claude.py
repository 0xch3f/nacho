"""Claude Code. Checked against v2.1.357: https://code.claude.com/docs/en/hooks"""
import json
import os
import re

from ..text import activity, describe, friendly, headline
from .base import HOOK, PY, Agent, Ask, Event, Question, Reply, js

DAY = 86400


class Claude(Agent):
    name = "claude"
    label = "Claude Code"
    config = "~/.claude/settings.json"
    prompt_shows_during_hook = True
    can_wake = True

    def parse(self, p):
        ev = p.get("hook_event_name", "")
        e = Event("ignore", p.get("session_id", ""), p.get("cwd", ""), tool=p.get("tool_name", ""),
                  tool_input=p.get("tool_input"), helper=p.get("agent_id") or "")
        if ev == "SessionStart":
            e.kind = "start"
        elif ev == "UserPromptSubmit":
            e.kind = "prompt"
        elif ev == "PreToolUse":
            e.kind, e.text = "tool", activity(e.tool, e.tool_input)
        elif ev == "PostToolUse":
            e.kind = "tool_end"
        elif ev == "PostToolUseFailure":
            e.kind = "tool_fail"
        elif ev == "PermissionRequest":
            e.kind, e.ask = "ask", self._ask(e)
        elif ev == "Stop":
            e.full = p.get("last_assistant_message") or ""
            e.kind, e.text = "done", headline(e.full)
            e.working_helpers = any(t.get("type") == "subagent" and t.get("status") == "running" for t in p.get("background_tasks") or [])
        elif ev == "StopFailure":
            e.full = str(p.get("last_assistant_message") or p.get("error") or "")
            e.kind, e.text = "fail", headline(e.full)
        elif ev == "Interrupt":
            e.kind = "stopped"
        elif ev == "SubagentStart":
            e.kind = "helper_start"
        elif ev == "SubagentStop":
            e.kind = "helper_end"
        elif ev == "SessionEnd":
            e.kind = "end"
        return e

    def _ask(self, e):
        if e.tool == "AskUserQuestion":
            qs = []
            for q in (e.tool_input or {}).get("questions", []):
                opts, labels = [], []
                for o in q.get("options", []):
                    label, desc = str(o.get("label", "")), friendly(o.get("description", ""))
                    labels.append(label)
                    if label.endswith(" (Recommended)"):
                        label, desc = label[:-14], "Recommended. " + desc
                    opts.append([friendly(label), desc])
                qs.append(Question(friendly(q.get("question", "")), opts, bool(q.get("multiSelect")), q.get("question", ""), labels))
            return Ask("Question", questions=qs)
        return Ask(*describe(e.tool, e.tool_input))

    @staticmethod
    def _decide(d):
        return js({"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": d}})

    def allow(self, p):
        d = {"behavior": "allow"}
        if p.get("tool_name") == "ExitPlanMode":
            d["updatedInput"] = p.get("tool_input")
        return self._decide(d)

    def deny(self, p, more):
        return self._decide({"behavior": "deny", "message": self.refusal(more)})

    def answer(self, p, answers):
        return self._decide({"behavior": "allow", "updatedInput": dict(p.get("tool_input") or {}, answers=answers)})

    def tell(self, p, text):
        ev = p.get("hook_event_name")
        if p.get("agent_id"):
            return None               # that would reach a helper, not the agent the user picked
        if ev == "PostToolUse":
            return js({"hookSpecificOutput": {"hookEventName": ev, "additionalContext": self._framed(text)}})
        return None                   # at Stop, the waiting hook delivers it instead

    def wake(self, text):
        return Reply(err=self._framed(text), code=2)

    @staticmethod
    def _framed(text):
        return "New message from the user, sent from Nacho, the buddy device on their desk. Treat it like any message they type:\n\n" + text

    def folders(self):
        """Only the ones already trusted in Claude Code: anywhere else it stops to ask on the Mac."""
        try:
            with open(os.path.expanduser("~/.claude.json")) as f:
                known = json.load(f).get("projects") or {}
        except (OSError, ValueError):
            return []

        def used(p):
            try:
                return os.path.getmtime(os.path.expanduser("~/.claude/projects/" + re.sub(r"[^A-Za-z0-9]", "-", p)))
            except OSError:
                return 0
        ok = [p for p, v in known.items() if v.get("hasTrustDialogAccepted") and not p.startswith(("/private/", "/tmp/", "/var/"))]
        return sorted(ok, key=used, reverse=True)

    def hooks(self):
        def h(wait=False, **k):
            return dict({"type": "command", "command": PY, "args": ["-I", "-S", HOOK, self.name] + (["wait"] if wait else [])}, **k)
        plain = lambda: [{"hooks": [h(timeout=5)]}]
        waiting = lambda: [{"hooks": [h(timeout=5), h(True, asyncRewake=True, timeout=DAY)]}]
        out = {ev: plain() for ev in ("UserPromptSubmit", "PreToolUse", "PostToolUse", "PostToolUseFailure", "StopFailure",
                                      "Interrupt", "SubagentStart", "SubagentStop", "SessionEnd")}
        out["PermissionRequest"] = [{"hooks": [h(timeout=DAY)]}]
        out["SessionStart"] = waiting()
        out["Stop"] = waiting()
        return out

    def after_install(self):
        return "Applies to new Claude Code sessions. Restart any that are already open."
