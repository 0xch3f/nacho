"""Gemini CLI. Written from https://geminicli.com/docs/hooks/reference; not yet run against a live Gemini.

Gemini's Notification hook can't grant permission, so requests show on the device but are answered on the Mac."""
from ..text import activity, describe, friendly, headline
from .base import Agent, Ask, Event, js


class Gemini(Agent):
    name = "gemini"
    label = "Gemini CLI"
    config = "~/.gemini/settings.json"

    def parse(self, p):
        ev = p.get("hook_event_name", "")
        e = Event("ignore", p.get("session_id", ""), p.get("cwd", ""), tool=p.get("tool_name", ""), tool_input=p.get("tool_input"))
        kind = {"SessionStart": "start", "BeforeAgent": "prompt", "BeforeTool": "tool", "AfterTool": "tool_end",
                "AfterAgent": "done", "SessionEnd": "end"}.get(ev)
        if kind:
            e.kind = kind
        if kind == "tool":
            e.text = activity(e.tool, e.tool_input)
        elif kind == "done":
            e.full = p.get("prompt_response") or ""
            e.text = headline(e.full)
        elif ev == "Notification" and p.get("notification_type") == "ToolPermission":
            d = p.get("details") or {}
            title, body, cut = describe(d.get("tool_name") or ("run_shell_command" if d.get("command") else "a tool"), d)
            e.kind, e.ask = "ask", Ask(title, friendly(p.get("message", "")) + "\n" + body, cut, answerable=False)
        return e

    def tell(self, p, text):
        msg = "New message from the user, sent from Nacho, the buddy device on their desk:\n\n" + text
        if p.get("hook_event_name") == "AfterTool":
            return js({"hookSpecificOutput": {"hookEventName": "AfterTool", "additionalContext": msg}})
        if p.get("hook_event_name") == "AfterAgent":
            return js({"decision": "deny", "reason": msg})
        return None

    def start(self, text):
        return ["-i", text]

    def hooks(self):
        return {ev: [{"hooks": [{"type": "command", "name": "nacho", "command": self.command(), "timeout": 5000}]}]
                for ev in ("SessionStart", "BeforeAgent", "BeforeTool", "AfterTool", "AfterAgent", "Notification", "SessionEnd")}

    def after_install(self):
        return "Gemini doesn't let hooks approve anything, so the device shows its requests but you answer on the Mac."
