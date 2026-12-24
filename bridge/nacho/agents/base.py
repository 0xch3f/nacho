"""The only file a new agent needs to understand.

To support another CLI, subclass Agent, translate its hook payloads into Events, and say how
its hooks expect an answer. Nothing in the hub, the links or the firmware knows about providers.
"""
from __future__ import annotations

import json
import os
import shutil
import sys
import time
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional

ROOT = os.path.realpath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
HOOK = os.path.join(ROOT, "bridge", "hook.py")
PY = os.path.join(ROOT, ".venv", "bin", "python")


@dataclass
class Question:
    text: str
    options: List[List[str]]          # [label, description]
    multi: bool = False
    key: str = ""                     # what the agent calls this question
    labels: List[str] = field(default_factory=list)  # exact labels to answer with


@dataclass
class Ask:
    title: str
    body: str = ""
    cut: bool = False                 # too long to show in full, so the device may not approve it
    questions: List[Question] = field(default_factory=list)  # empty for a plain yes/no
    answerable: bool = True           # False: the agent only takes answers at the keyboard


@dataclass
class Event:
    """kind: start, prompt, tool, tool_end, tool_fail, ask, done, fail, stopped, helper_start,
    helper_end, end, or ignore."""
    kind: str
    session: str = ""
    cwd: str = ""
    text: str = ""                    # activity, summary or error, depending on kind
    full: str = ""                    # done, fail: everything it said, as it wrote it
    ask: Optional[Ask] = None
    tool: str = ""
    tool_input: Any = None
    helper: str = ""                  # id of the subagent this came from, if any
    working_helpers: bool = False     # done, but helpers are still running


@dataclass
class Reply:
    out: str = ""
    err: str = ""
    code: int = 0

    def wire(self) -> Dict[str, Any]:
        return {"out": self.out, "err": self.err, "code": self.code}


def js(o) -> Reply:
    return Reply(out=json.dumps(o))


class Agent:
    name = ""                         # used on the wire; the device picks a look from it
    label = ""
    prompt_shows_during_hook = False  # True: safe to hold a request as long as we like
    can_wake = False                  # can a message reach it while it's idle?

    def parse(self, p: Dict[str, Any]) -> Event:
        raise NotImplementedError

    def allow(self, p) -> Reply:
        raise NotImplementedError

    def deny(self, p, more: bool) -> Reply:  # more: a message from the user follows
        raise NotImplementedError

    def answer(self, p, answers: Dict[str, str]) -> Reply:
        raise NotImplementedError

    def tell(self, p, text: str) -> Optional[Reply]:
        """Pass a message along in reply to this event, or None if this event can't carry one."""
        return None

    def wake(self, text: str) -> Reply:
        raise NotImplementedError

    # -- starting a new one from the device ------------------------------------------------
    def start(self, text: str) -> List[str]:
        """Arguments that open an interactive session working on this."""
        return [text]

    def folders(self) -> List[str]:
        """Projects it has been used in and may work in without asking first, latest first."""
        return []

    def connected(self) -> bool:
        try:
            return any(self._ours(g) for gs in (self._load(os.path.expanduser(self.config)).get("hooks") or {}).values() for g in gs)
        except (OSError, ValueError):
            return False

    @staticmethod
    def refusal(more: bool) -> str:
        """Deliberately doesn't carry the user's words: agents rightly distrust instructions that
        turn up inside a tool result. Those follow separately, as a message."""
        if more:
            return "The user declined this and is sending a message about it. Stop here and wait for it."
        return "The user declined this. Don't retry it; ask what they'd prefer."

    # -- installing hooks ------------------------------------------------------------------
    config = ""                       # settings file the hooks live in

    def hooks(self) -> Dict[str, List[Dict[str, Any]]]:
        raise NotImplementedError

    def after_install(self) -> str:
        return ""

    def command(self, wait=False) -> str:
        return "'%s' -I -S '%s' %s%s" % (PY, HOOK, self.name, " wait" if wait else "")

    @staticmethod
    def _ours(group) -> bool:
        return HOOK in json.dumps(group, ensure_ascii=False)

    def _load(self, path) -> Dict[str, Any]:
        if not os.path.exists(path):
            return {}
        with open(path) as f:
            text = f.read()
        return json.loads(text) if text.strip() else {}

    def _write(self, path, data):
        path = os.path.realpath(path)  # keep symlinked dotfiles symlinked
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if os.path.exists(path):
            backup = path + ".before-nacho-" + time.strftime("%Y%m%d-%H%M%S")
            if not os.path.exists(backup):   # keep the older copy if run twice in a second
                shutil.copy2(path, backup)
        tmp = path + ".tmp"
        with open(tmp, "w") as f:
            json.dump(data, f, indent=2, ensure_ascii=False)
            f.write("\n")
        if os.path.exists(path):
            shutil.copymode(path, tmp)
        os.replace(tmp, path)

    def uninstall(self, path=None) -> bool:
        path = os.path.expanduser(path or self.config)
        data = self._load(path)
        hooks = data.get("hooks") or {}
        changed = False
        for ev in list(hooks):
            keep = [g for g in hooks[ev] if not self._ours(g)]
            changed |= len(keep) != len(hooks[ev])
            if keep:
                hooks[ev] = keep
            else:
                del hooks[ev]
        if changed:
            if not hooks:
                data.pop("hooks", None)
            self._write(path, data)
        return changed

    def install(self, path=None) -> str:
        path = os.path.expanduser(path or self.config)
        data = self._load(path)       # raises on broken JSON rather than overwriting it
        hooks = data.setdefault("hooks", {})
        for ev in list(hooks):
            hooks[ev] = [g for g in hooks[ev] if not self._ours(g)]
        for ev, groups in self.hooks().items():
            hooks.setdefault(ev, []).extend(groups)
        data["hooks"] = {k: v for k, v in hooks.items() if v}
        self._write(path, data)
        return path
