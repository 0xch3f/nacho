"""OpenAI Codex CLI. Written from https://developers.openai.com/codex/hooks; not yet run against a live Codex."""
from ..text import activity, describe, headline
from .base import Agent, Ask, Event, js


class Codex(Agent):
    name = "codex"
    label = "Codex"
    config = "~/.codex/hooks.json"
    HOLD = 60                         # Codex shows its own prompt only after the hook gives up

    def parse(self, p):
        ev = p.get("hook_event_name", "")
        e = Event("ignore", p.get("session_id", ""), p.get("cwd", ""), tool=p.get("tool_name", ""),
                  tool_input=p.get("tool_input"), helper=p.get("agent_id") or "")
        kind = {"SessionStart": "start", "UserPromptSubmit": "prompt", "PreToolUse": "tool", "PostToolUse": "tool_end",
                "PermissionRequest": "ask", "Stop": "done", "SubagentStart": "helper_start", "SubagentStop": "helper_end",
                "SessionEnd": "end", "Interrupt": "stopped"}.get(ev)
        if kind:
            e.kind = kind
        if kind == "tool":
            e.text = activity(e.tool, e.tool_input)
        elif kind == "ask":
            e.ask = Ask(*describe(e.tool, e.tool_input))
        elif kind == "done":
            e.full = p.get("last_assistant_message") or ""
            e.text = headline(e.full)
        return e

    @staticmethod
    def _decide(d):
        return js({"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": d}})

    def allow(self, p):
        return self._decide({"behavior": "allow"})

    def deny(self, p, more):
        return self._decide({"behavior": "deny", "message": self.refusal(more)})

    def tell(self, p, text):
        ev = p.get("hook_event_name")
        msg = "New message from the user, sent from Nacho, the buddy device on their desk:\n\n" + text
        if p.get("agent_id"):
            return None
        if ev == "PostToolUse":
            return js({"hookSpecificOutput": {"hookEventName": ev, "additionalContext": msg}})
        if ev == "Stop":
            return js({"decision": "block", "reason": msg})
        return None

    def hooks(self):
        out = {ev: [{"hooks": [{"type": "command", "command": self.command(), "timeout": 5}]}]
               for ev in ("SessionStart", "UserPromptSubmit", "PreToolUse", "PostToolUse", "Stop", "SubagentStart", "SubagentStop")}
        out["PermissionRequest"] = [{"hooks": [{"type": "command", "command": self.command(), "timeout": self.HOLD + 10}]}]
        for ev in ("SessionEnd", "Interrupt"):  # Codex caps these at 3 seconds
            out[ev] = [{"hooks": [{"type": "command", "command": self.command(), "timeout": 3}]}]
        return out

    def after_install(self):
        return "Open Codex and run /hooks once to review and trust them; Codex ignores them until you do."
