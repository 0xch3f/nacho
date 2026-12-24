"""Runs inside Claude Code, Codex or Gemini as a hook. Hands the event to the bridge and
prints whatever the bridge says. Does nothing at all if the bridge isn't running.

Usage: hook.py <provider> [wait]      Standard library only, so it starts in ~10 ms.
"""
import json
import os
import socket
import sys


def main():
    if os.environ.get("NACHO_OFF"):
        return 0
    home = os.environ.get("NACHO_HOME") or os.path.expanduser("~/.nacho")
    raw = sys.stdin.read()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(1.5)
    try:
        payload = json.loads(raw)
        s.connect(os.path.join(home, "bridge.sock"))
        msg = {"provider": sys.argv[1], "wait": "wait" in sys.argv[2:], "payload": payload,
               "pid": os.getppid(), "entry": os.environ.get("CLAUDE_CODE_ENTRYPOINT", ""),
               "start": os.environ.get("NACHO_START", "")}
        s.sendall(json.dumps(msg).encode() + b"\n")
        # The bridge says straight away whether this one needs a person.
        f = s.makefile("rb")
        head = json.loads(f.readline() or b"{}")
        if head.get("hold"):
            s.settimeout(None)
            head = json.loads(f.readline() or b"{}")
    except (OSError, ValueError):
        return 0
    if head.get("out"):
        sys.stdout.write(head["out"])
    if head.get("err"):
        sys.stderr.write(head["err"])
    return head.get("code", 0)


sys.exit(main())
