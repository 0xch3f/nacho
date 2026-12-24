"""Ways to reach the device: USB, encrypted Wi-Fi, or a simulator process. All carry one JSON object per line."""
from __future__ import annotations

import asyncio
import hashlib
import hmac
import json
import logging
import os
import queue
import secrets
import struct
import threading
import time

from . import config

log = logging.getLogger("nacho")
PORT = 4747
CHUNK, AHEAD = 3000, 4                       # an update goes out in pieces, a few at a time
SLOT = 0x330000                              # room for one copy of the firmware (default_8MB.csv)
ESPRESSIF = 0x303A


class Link:
    kind = "?"

    def __init__(self, manager):
        self.m = manager
        self.buf = b""
        self.last = time.time()
        self.hello = asyncio.get_event_loop().create_future()
        self.closed = False

    def feed(self, data):
        self.buf += data
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            line = line.strip()
            if not line.startswith(b"{"):
                continue            # boot messages and the like
            try:
                o = json.loads(line)
            except ValueError:
                continue
            self.last = time.time()
            if o.get("t") == "hello" and o.get("app") == "nacho":
                if not self.hello.done():
                    self.hello.set_result(o)
            elif self.hello.done():
                self.m.received(self, o)
        if len(self.buf) > 65536:
            self.buf = b""

    def send(self, o):
        if not self.closed:
            self.write(json.dumps(o, separators=(",", ":")).encode() + b"\n")

    def write(self, data):
        raise NotImplementedError

    def close(self):
        if not self.closed:
            self.closed = True
            self.m.lost(self)


class UsbLink(Link):
    kind = "usb"

    def __init__(self, manager, port):
        super().__init__(manager)
        import serial
        self.port = port
        self.ser = serial.Serial(port, 115200, timeout=.1, write_timeout=2, exclusive=True)
        self.loop = asyncio.get_event_loop()
        self.q: "queue.Queue" = queue.Queue(200)
        threading.Thread(target=self._read, daemon=True).start()
        threading.Thread(target=self._write, daemon=True).start()

    def _read(self):
        try:
            while not self.closed:
                d = self.ser.read(self.ser.in_waiting or 1)
                if d:
                    self.loop.call_soon_threadsafe(self.feed, d)
        except Exception:  # noqa: BLE001 - unplugged
            pass
        if not self.loop.is_closed():
            self.loop.call_soon_threadsafe(self.close)

    def _write(self):
        try:
            while True:
                d = self.q.get()
                if d is None:
                    break
                self.ser.write(d)
        except Exception:  # noqa: BLE001 - unplugged
            if not self.loop.is_closed():
                self.loop.call_soon_threadsafe(self.close)
        finally:
            try:
                self.ser.close()
            except Exception:  # noqa: BLE001
                pass

    def write(self, data):
        try:
            self.q.put_nowait(data)
        except queue.Full:
            self.close()

    def close(self):
        if not self.closed:
            super().close()
            try:
                self.q.put_nowait(None)
            except queue.Full:
                pass


class Sealed:
    """AES-256-GCM frames keyed from a shared secret that was handed over by USB cable.

    Both sides contribute a random value per connection, so nothing recorded can be replayed."""
    def __init__(self, key: bytes, theirs: bytes, mine: bytes):
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM
        k = lambda label: AESGCM(hmac.new(key, label + theirs + mine, hashlib.sha256).digest())
        self.tx, self.rx, self.nt, self.nr = k(b"m2d"), k(b"d2m"), 0, 0

    def seal(self, d):
        n = self.nt.to_bytes(12, "big")
        self.nt += 1
        c = self.tx.encrypt(n, d, None)
        return struct.pack(">H", len(c)) + c

    def open(self, c):
        n = self.nr.to_bytes(12, "big")
        self.nr += 1
        return self.rx.decrypt(n, c, None)


class WifiLink(Link):
    kind = "wifi"

    def __init__(self, manager, reader, writer, sealed):
        super().__init__(manager)
        self.r, self.w, self.s = reader, writer, sealed
        self.task = asyncio.ensure_future(self._read())

    @classmethod
    async def connect(cls, manager, host, key):
        r, w = await asyncio.wait_for(asyncio.open_connection(host, PORT), 4)
        try:
            theirs, mine = await asyncio.wait_for(r.readexactly(16), 4), secrets.token_bytes(16)
            w.write(mine)
            return cls(manager, r, w, Sealed(key, theirs, mine))
        except Exception:
            w.close()
            raise

    async def _read(self):
        try:
            while True:
                n = struct.unpack(">H", await self.r.readexactly(2))[0]
                self.feed(self.s.open(await self.r.readexactly(n)))
        except asyncio.CancelledError:
            pass
        except Exception:  # noqa: BLE001 - closed, or a frame that failed to authenticate
            self.close()

    def write(self, data):
        for i in range(0, len(data), 2048):
            self.w.write(self.s.seal(data[i:i + 2048]))

    def close(self):
        if not self.closed:
            super().close()
            self.task.cancel()
            self.w.close()


class SimLink(Link):
    kind = "sim"

    @classmethod
    async def start(cls, manager, argv):
        self = cls(manager)
        self.p = await asyncio.create_subprocess_exec(*argv, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, limit=1 << 20)
        self.task = asyncio.ensure_future(self._read())
        return self

    async def _read(self):
        while True:
            d = await self.p.stdout.read(65536)
            if not d:
                break
            self.feed(d)
        self.close()

    def write(self, data):
        self.p.stdin.write(data)


class Beacon(asyncio.DatagramProtocol):
    """Hears the buddy call out when its address has changed."""

    def __init__(self, links):
        self.links = links

    def datagram_received(self, data, addr):
        self.links.on_beacon(data, addr[0])

    def error_received(self, exc):
        pass


class Links:
    def __init__(self, hub, sim=None, port=None):
        self.hub, self.sim, self.port = hub, sim, port
        hub.links = self
        self.cfg = config.load()
        self.active = None
        self.paused_until = 0.0
        self.shun = {}
        self.waiting = {}                    # replies we're expecting, by message type
        self.updating = None                 # what the buddy says while it's being updated
        self.heard = None                    # where the buddy last called out from
        self.wake = asyncio.Event()

    def on_beacon(self, data, ip):
        """Signed with our key, so a stranger on the network can't make us look elsewhere."""
        key = self.cfg.get("key")
        if not key or len(data) != 54 or data[:6] != b"NACHO1":
            return
        if not hmac.compare_digest(hmac.new(bytes.fromhex(key), b"bcn" + data[6:22], hashlib.sha256).digest(), data[22:]):
            return
        if ip != self.heard:
            log.info("Buddy called from %s", ip)
        self.heard = ip
        if self.active and self.active.kind == "wifi" and time.time() - self.active.last > 8:
            self.active.close()              # it only calls when it has lost us
        if not self.active:
            self.wake.set()

    def remember(self, ip):
        if ip and ip != self.cfg.get("ip"):
            self.cfg["ip"] = ip
            config.save(self.cfg)

    def received(self, link, o):
        t = o.get("t")
        if t == "fw":
            if self.updating:
                self.updating.put_nowait(o)
        elif t in ("wifi", "nets"):
            if t in self.waiting and not self.waiting[t].done():
                self.waiting[t].set_result(o)
        elif link is self.active:
            self.hub.on_device(o)

    def lost(self, link):
        if link is self.active:
            if self.updating:
                self.updating.put_nowait({"err": "The connection dropped"})
            self.active = None
            self.hub.detached(link)

    async def _adopt(self, link):
        """Only a device that introduces itself as Nacho gets to answer anything."""
        for _ in range(4):
            link.send({"t": "hi"})
            try:
                hello = await asyncio.wait_for(asyncio.shield(link.hello), 1.5)
                break
            except asyncio.TimeoutError:
                if link.closed:
                    return False
        else:
            link.close()
            return False
        if link.closed:                      # it hung up while we were saying hello
            return False
        old, self.active = self.active, link
        if old:
            old.close()
        self.hub.device = {k: hello.get(k) for k in ("id", "fw", "wifi", "build", "up")}
        self.hub.attached(link)
        if link.kind == "usb" and self.cfg.get("key") and hello.get("wifi"):
            self.remember(hello.get("ip"))    # plugging in for a moment is enough to find it again
        return True

    async def run(self):
        if self.sim:
            await self._adopt(await SimLink.start(self, self.sim))
            return
        try:
            await asyncio.get_event_loop().create_datagram_endpoint(lambda: Beacon(self), local_addr=("0.0.0.0", PORT))
        except OSError as e:
            log.info("Can't listen for address changes: %s", e)
        wifi_at = 0.0
        while True:
            try:
                if time.time() > self.paused_until:
                    if (not self.active or self.active.kind != "usb") and not self.updating:
                        await self._try_usb()
                    if not self.active and self.cfg.get("key") and (self.wake.is_set() or time.time() - wifi_at > 5):
                        self.wake.clear()
                        wifi_at = time.time()
                        await self._try_wifi()
                quiet = time.time() - self.active.last if self.active else 0
                if quiet > 8:
                    self.active.send({"t": "hi"})      # it answers at once if it's still there
                if quiet > 30:
                    log.info("Device went quiet")
                    self.active.close()
            except Exception:  # noqa: BLE001 - keep looking for the device whatever happens
                log.debug("link", exc_info=True)
            try:
                await asyncio.wait_for(self.wake.wait(), 1.5)
                await asyncio.sleep(.2)
            except asyncio.TimeoutError:
                pass

    async def _try_usb(self):
        from serial.tools import list_ports
        found = [self.port] if self.port else [p.device for p in list_ports.comports() if p.vid == ESPRESSIF]
        for dev in found:
            if time.time() < self.shun.get(dev, 0):
                continue
            try:
                link = UsbLink(self, dev)
            except Exception as e:  # noqa: BLE001 - busy, or just unplugged
                log.debug("%s: %s", dev, e)
                continue
            if await self._adopt(link):
                return
            self.shun[dev] = time.time() + 20   # some other ESP32 board

    async def _try_wifi(self):
        for host in dict.fromkeys(h for h in (self.heard, self.cfg.get("ip"), self.cfg.get("host")) if h):
            try:
                link = await WifiLink.connect(self, host, bytes.fromhex(self.cfg["key"]))
            except Exception as e:  # noqa: BLE001 - asleep, out of range, or a different network
                log.debug("%s: %s", host, e)
                continue
            if await self._adopt(link):
                self.remember(link.w.get_extra_info("peername")[0])
                return

    async def ask(self, o, secs):
        """Send something that has one answer, of the same type."""
        if not self.active:
            return {"err": "The buddy isn't connected"}
        f = self.waiting[o["t"]] = asyncio.get_event_loop().create_future()
        self.active.send(o)
        try:
            return await asyncio.wait_for(f, secs)
        except asyncio.TimeoutError:
            return {"err": "The buddy didn't reply"}

    async def update(self, path, patience=240):
        """Put new firmware on the device through whatever link is up. It keeps the old copy until
        the new one has reached us, and goes back to it by itself if that never happens."""
        with open(path, "rb") as f:
            image = f.read()
        if len(image) < 4096 or image[0] != 0xE9 or image[12:14] != b"\x09\x00" or len(image) > SLOT:
            return {"ok": False, "error": "That isn't firmware for this device"}
        build = image[-32:].hex()[:12]       # the image ends with its own checksum, and the device reports it
        link = self.active
        if not link:
            return {"ok": False, "error": "The buddy isn't connected"}
        if self.updating:
            return {"ok": False, "error": "An update is already running"}
        if self.hub.device.get("build") == build:
            return {"ok": True, "same": True}
        if not self.hub.device.get("build"):
            return {"ok": False, "error": "This version of the buddy needs the cable for its next update"}
        import base64
        q = self.updating = asyncio.Queue()
        ahead = 1 if link.kind == "usb" else AHEAD   # the cable has no way to say "wait"
        log.info("Updating the buddy over %s", link.kind)
        try:
            link.send({"t": "fw", "size": len(image), "sha": hashlib.sha256(image).hexdigest()})
            sent, r = 0, await asyncio.wait_for(q.get(), 20)
            while not r.get("done"):
                if r.get("err"):
                    return {"ok": False, "error": r["err"]}
                while sent < len(image) and sent < r["at"] + CHUNK * ahead:
                    part = image[sent:sent + CHUNK]
                    link.send({"t": "fw", "at": sent, "d": base64.b64encode(part).decode()})
                    sent += len(part)
                r = await asyncio.wait_for(q.get(), 20)
        except asyncio.TimeoutError:
            return {"ok": False, "error": "The buddy stopped answering"}
        finally:
            self.updating = None
        told = time.time()
        self.paused_until = max(self.paused_until, told + 3)
        link.close()                         # it's restarting
        while time.time() < told + patience:
            await asyncio.sleep(.5)
            if not self.active:
                continue
            now = self.hub.device
            if now.get("build") == build:
                log.info("Updated to %s", now.get("fw"))
                return {"ok": True, "fw": now.get("fw")}
            if (now.get("up") or 0) / 1000 < time.time() - told:
                return {"ok": False, "error": "The new version didn't work, so it went back to the one it had"}
            self.active.close()              # we caught it just before it restarted
        return {"ok": False, "error": "It took the update but hasn't come back yet. Check again with: nacho status"}

    async def control(self, m):
        if m["ctl"] == "release":            # let the flasher have the port
            self.paused_until = time.time() + float(m.get("seconds", 90))
            if self.active and self.active.kind == "usb":
                self.active.close()
            await asyncio.sleep(.4)
            return {"ok": True}
        if m["ctl"] == "resume":
            self.paused_until = 0
            return {"ok": True}
        if m["ctl"] == "update":
            return await self.update(m["path"])
        if m["ctl"] == "nets":
            if not self.active:
                return {"ok": False, "error": "The buddy isn't connected"}
            r = await self.ask({"t": "nets", "forget": m.get("forget") or ""}, 8)
            return {"ok": False, "error": r["err"]} if r.get("err") else dict(r, ok=True)
        if m["ctl"] == "wifi":
            if not self.active or self.active.kind != "usb":
                return {"ok": False, "error": "Plug the buddy in with USB first. Wi-Fi details only ever travel over the cable."}
            if m.get("later"):
                r = await self.ask({"t": "wifi", "ssid": m["ssid"], "pass": m["pass"], "later": True}, 8)
                return {"ok": True} if r.get("ok") else {"ok": False, "error": r.get("err") or "Couldn't save it"}
            key = secrets.token_hex(32)
            r = await self.ask({"t": "wifi", "ssid": m["ssid"], "pass": m["pass"], "key": key}, 25)
            if not r.get("ok"):
                return {"ok": False, "error": r.get("err") or "Couldn't join that network"}
            self.cfg.update(key=key, host=r["host"], ip=r["ip"])
            config.save(self.cfg)
            return {"ok": True, "ip": r["ip"], "host": r["host"]}
        return {"ok": False, "error": "unknown command"}
