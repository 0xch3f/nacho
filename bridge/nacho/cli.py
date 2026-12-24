from __future__ import annotations

import argparse
import asyncio
import getpass
import json
import logging
import os
import plistlib
import shlex
import socket
import subprocess
import sys

from . import config
from .agents import AGENTS
from .agents.base import PY, ROOT

LABEL = "local.nacho"
PLIST = os.path.expanduser("~/Library/LaunchAgents/%s.plist" % LABEL)


def ask_bridge(o, timeout=40):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        s.connect(config.SOCK)
    except OSError:
        return None
    s.sendall(json.dumps(o).encode() + b"\n")
    return json.loads(s.makefile().readline() or "{}")


async def serve(args):
    from .hub import Hub
    from .links import Links
    from .voice import Voice
    if ask_bridge({"ctl": "status"}, 2) is not None:
        sys.exit("nacho is already running.")
    config.ensure_home()
    if os.path.exists(config.SOCK):
        os.unlink(config.SOCK)
    hub = Hub(None if args.no_voice else Voice())
    links = Links(hub, sim=shlex.split(args.sim) if args.sim else None, port=args.port)
    old = os.umask(0o177)            # only this user may talk to the socket: it can approve commands
    try:
        server = await asyncio.start_unix_server(hub.on_hook, config.SOCK, limit=16 << 20)
    finally:
        os.umask(old)
    logging.info("Ready. Looking for your buddy...")
    try:
        await asyncio.gather(server.serve_forever(), hub.upkeep(), links.run())
    finally:
        if os.path.exists(config.SOCK):
            os.unlink(config.SOCK)


def pick(names):
    bad = [n for n in names if n not in AGENTS]
    if bad:
        sys.exit("Unknown agent: %s. Choose from: %s" % (", ".join(bad), ", ".join(AGENTS)))
    return [AGENTS[n] for n in names]


def main():
    ap = argparse.ArgumentParser(prog="nacho", description="A desk terminal that shows your coding agents and answers them.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run", help="run the bridge in this terminal")
    r.add_argument("--port", help="serial port, if it isn't found automatically")
    r.add_argument("--no-voice", action="store_true")
    r.add_argument("--sim", help=argparse.SUPPRESS)
    r.add_argument("-v", "--verbose", action="store_true")
    for c, h in (("connect", "add hooks for an agent: claude, codex or gemini"), ("disconnect", "remove them again")):
        p = sub.add_parser(c, help=h)
        p.add_argument("agents", nargs="+")
        p.add_argument("--config", help="settings file to change instead of the default")
    sub.add_parser("status", help="show what's connected")
    w = sub.add_parser("wifi", help="let the buddy work without a cable; run it once for each network, it remembers five")
    w.add_argument("--later", action="store_true", help="save a network that isn't in range right now")
    w.add_argument("--list", action="store_true", help="show the networks it knows")
    w.add_argument("--forget", metavar="NAME", help="remove one")
    sub.add_parser("flash", help="build the firmware and put it on the device, by cable if it is plugged in, otherwise over Wi-Fi")
    p = sub.add_parser("autostart", help="start the bridge at login")
    p.add_argument("state", choices=["on", "off"])
    a = ap.parse_args()

    if a.cmd == "run":
        logging.basicConfig(level=logging.DEBUG if a.verbose else logging.INFO, format="%(asctime)s  %(message)s", datefmt="%H:%M:%S")
        for noisy in ("asyncio", "pywhispercpp"):
            logging.getLogger(noisy).setLevel(logging.WARNING)
        try:
            asyncio.run(serve(a))
        except KeyboardInterrupt:
            pass
    elif a.cmd == "connect":
        for g in pick(a.agents):
            print("%s: hooks added to %s" % (g.label, g.install(a.config)))
            if g.after_install():
                print("  " + g.after_install())
    elif a.cmd == "disconnect":
        for g in pick(a.agents):
            print("%s: %s" % (g.label, "hooks removed" if g.uninstall(a.config) else "nothing to remove"))
    elif a.cmd == "status":
        s = ask_bridge({"ctl": "status"})
        if s is None:
            sys.exit("The bridge isn't running. Start it with: nacho run")
        print("Buddy:  " + ("connected over %s, version %s" % (s["link"], s["device"].get("fw")) if s["link"] else "not connected"))
        for x in s["agents"]:
            print("  %-7s %-20s %-5s %s" % (x["p"], x["n"], x["s"], x["a"] if x["s"] == "work" else x["m"]))
        if not s["agents"]:
            print("  no agents yet")
    elif a.cmd == "wifi":
        if ask_bridge({"ctl": "status"}) is None:
            sys.exit("Start the bridge first: nacho run")
        if a.list or a.forget:
            res = ask_bridge({"ctl": "nets", "forget": a.forget})
            if not res.get("ok"):
                sys.exit("That didn't work: " + res.get("error", "unknown error"))
            for n in res["list"]:
                print("  " + n + ("  (connected)" if n == res.get("on") else ""))
            if not res["list"]:
                print("  no networks saved")
            return
        ssid = input("Wi-Fi name (2.4 GHz): ").strip()
        res = ask_bridge({"ctl": "wifi", "ssid": ssid, "pass": getpass.getpass("Password (leave empty if it has none): "), "later": a.later})
        print(("Saved. It will use it when it's in range." if a.later else "Done. You can unplug it now.") if res.get("ok") else "That didn't work: " + res.get("error", "unknown error"))
        sys.exit(0 if res.get("ok") else 1)
    elif a.cmd == "flash":
        pio = [os.path.join(ROOT, ".venv/bin/pio"), "run", "-d", os.path.join(ROOT, "firmware")]
        code = subprocess.call(pio)
        if code:
            sys.exit(code)
        if (ask_bridge({"ctl": "status"}) or {}).get("link") == "wifi":
            print("Sending it over Wi-Fi. The buddy shows how far along it is.")
            res = ask_bridge({"ctl": "update", "path": os.path.join(ROOT, "firmware/.pio/build/cardputer-adv/firmware.bin")}, 400)
            if not res.get("ok"):
                sys.exit("That didn't work: " + res.get("error", "unknown error"))
            print("It already has this version." if res.get("same") else "Done. It's running %s." % res["fw"])
            return
        ask_bridge({"ctl": "release", "seconds": 300})
        code = subprocess.call(pio + ["-t", "upload"])
        ask_bridge({"ctl": "resume"})
        sys.exit(code)
    elif a.cmd == "autostart":
        dom = "gui/%d" % os.getuid()
        subprocess.call(["launchctl", "bootout", dom + "/" + LABEL], stderr=subprocess.DEVNULL)
        if a.state == "off":
            if os.path.exists(PLIST):
                os.unlink(PLIST)
            print("Autostart is off.")
            return
        config.ensure_home()
        logfile = os.path.join(config.HOME, "bridge.log")
        os.makedirs(os.path.dirname(PLIST), exist_ok=True)
        with open(PLIST, "wb") as f:
            plistlib.dump({"Label": LABEL, "ProgramArguments": [PY, "-m", "nacho", "run"], "RunAtLoad": True,
                           "KeepAlive": {"SuccessfulExit": False}, "EnvironmentVariables": {"PYTHONPATH": os.path.join(ROOT, "bridge")},
                           "StandardOutPath": logfile, "StandardErrorPath": logfile}, f)
        sys.exit(subprocess.call(["launchctl", "bootstrap", dom, PLIST]) or print("Autostart is on. Log: " + logfile))
