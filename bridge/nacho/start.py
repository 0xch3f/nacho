"""Starting a new agent from the device. It opens in a Terminal window on the Mac, like one you'd start yourself."""
import asyncio
import hashlib
import os
import secrets
import shlex
import shutil
import time

from . import config
from .agents import AGENTS
from .text import friendly

PATH = os.pathsep.join([os.environ.get("PATH", "")] + [os.path.expanduser(p) for p in (
    "~/.local/bin", "/opt/homebrew/bin", "/usr/local/bin", "~/.npm-global/bin", "~/.bun/bin")])
SHOWN = 12


def available():
    """Agents that are installed here and report to Nacho."""
    return {n: a for n, a in AGENTS.items() if shutil.which(a.name, path=PATH) and a.connected()}


def _private(path):
    """macOS asks before a background program may look in here, so don't look."""
    home = os.path.expanduser("~")
    return path.startswith(tuple(os.path.join(home, d) + "/" for d in ("Desktop", "Documents", "Downloads", "Library")) + ("/Volumes/",))


def folders():
    """{id: path}. The device only ever sends back an id, so it can't name a folder that isn't offered."""
    out = {}
    for p in config.load().get("folders", []) + [p for a in available().values() for p in a.folders()]:
        p = os.path.expanduser(p)
        if (_private(p) or os.path.isdir(p)) and len(out) < SHOWN:
            out[hashlib.sha256(p.encode()).hexdigest()[:10]] = p
    return out


def offer():
    agents, dirs, home = available(), folders(), os.path.expanduser("~")
    if not agents:
        return {"t": "dirs", "err": "No agent is set up here"}
    if not dirs:
        return {"t": "dirs", "err": "Use one on your Mac first"}
    tidy = lambda p: friendly("~" + p[len(home):] if p.startswith(home + "/") else p)
    return {"t": "dirs", "agents": [[n, a.label] for n, a in agents.items()],
            "list": [[k, friendly(os.path.basename(p)) or p, tidy(p)] for k, p in dirs.items()]}


def script(agent, path, text, token):
    """A leading space keeps the words from being read as an option or a subcommand ("update")."""
    argv = [shutil.which(agent.name, path=PATH) or agent.name] + (agent.start(" " + text) if text else [])
    lines = ["#!/bin/zsh", 'rm -f -- "$0"', "cd %s || exit 1" % shlex.quote(path), "export NACHO_START=" + token]
    if os.environ.get("NACHO_HOME"):
        lines.append("export NACHO_HOME=" + shlex.quote(os.environ["NACHO_HOME"]))
    return "\n".join(lines + ["clear", "exec " + shlex.join(argv), ""])


async def launch(provider, folder, text):
    """Returns (folder name, token) or raises ValueError with something to show on the device."""
    agent, path = available().get(provider), folders().get(folder)
    if not agent or not path:
        raise ValueError("That folder isn't available")
    config.ensure_home()
    for f in os.listdir(config.HOME):         # left over from a window that never opened
        old = os.path.join(config.HOME, f)
        if f.startswith("start-") and f.endswith(".command") and time.time() - os.path.getmtime(old) > 600:
            os.unlink(old)
    token = secrets.token_hex(8)
    name = os.path.join(config.HOME, "start-%s.command" % token)
    with os.fdopen(os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o700), "w") as f:
        f.write(script(agent, path, text, token))
    opener = shlex.split(os.environ.get("NACHO_OPEN", "")) or ["/usr/bin/open", "-a", "Terminal"]
    p = await asyncio.create_subprocess_exec(*opener, name, stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL)
    if await p.wait():
        os.path.exists(name) and os.unlink(name)
        raise ValueError("Couldn't open Terminal")
    return friendly(os.path.basename(path)), token
