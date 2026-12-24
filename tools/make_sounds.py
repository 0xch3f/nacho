"""Nacho's voice. Synthesises small pet noises and bakes them into the firmware.

    .venv/bin/python tools/make_sounds.py          writes firmware/lib/buddy/src/sounds.cpp, using STYLE below

Each noise is one or more syllables. A syllable has a gliding pitch, a mouth that opens and closes
(formants), and optionally a trill (the rolled "prrr") and some breath.
"""
import os

import numpy as np

ROOT = os.path.realpath(os.path.join(os.path.dirname(__file__), ".."))
HZ = 20000
STYLE = "critter"  # critter, clicks or owl
rng = np.random.default_rng(7)
# Mouth shapes: (centre Hz, strength, width) of each resonance
MOUTH = {"m": [(520, 1, 260), (1500, .10, 300), (2700, .03, 400)],      # closed, humming
         "i": [(720, 1, 300), (2500, .55, 420), (3500, .22, 500)],      # "ee"
         "e": [(980, 1, 380), (2100, .60, 420), (3300, .20, 500)],      # "eh"
         "a": [(1250, 1, 450), (1900, .55, 420), (3300, .16, 500)],     # "ah", wide open
         "u": [(640, 1, 280), (1250, .28, 320), (2600, .05, 400)]}      # "oo"


def glide(pts, n):
    """Smooth curve through (position 0..1, value) points."""
    x, y = np.linspace(0, 1, n), np.array([p[1] for p in pts], float)
    at = np.array([p[0] for p in pts], float)
    i = np.clip(np.searchsorted(at, x, side="right") - 1, 0, len(at) - 2)
    u = (x - at[i]) / (at[i + 1] - at[i])
    return y[i] + (y[i + 1] - y[i]) * (u * u * (3 - 2 * u))


def noise(n, cutoff):
    k = np.hanning(max(3, int(HZ / cutoff)))
    v = np.convolve(rng.standard_normal(n + len(k)), k / k.sum(), "same")[:n]
    return v / (np.abs(v).max() + 1e-9)


def syl(ms, pitch, mouth, loud=1, trill=0, trill_hz=27, vib=0, vib_hz=6, breath=.03, attack=.012, release=.35, size=.75, pure=.12):  # a smaller size is a bigger, calmer animal
    n = HZ * ms // 1000
    t = np.arange(n) / HZ
    f0 = glide(pitch, n) * (1 + .012 * noise(n, 25)) * (1 + vib * np.sin(2 * np.pi * vib_hz * t))
    roll = .5 + .5 * np.sin(2 * np.pi * trill_hz * t - np.pi / 2)
    f0 = f0 * (1 + .05 * trill * (roll - .5))
    ph = 2 * np.pi * np.cumsum(f0) / HZ
    keys = [(p, MOUTH[m]) for p, m in mouth]
    res = [[glide([(p, m[r][q] * (size if q == 0 else 1)) for p, m in keys], n) for q in range(3)] for r in range(3)]

    def through(f):
        return sum(g / (1 + ((f - c) / w) ** 2) for c, g, w in res)

    out = np.zeros(n)
    for k in range(1, 16):
        f = f0 * k
        out += np.sin(ph * k + k * k * .7) * through(f) / k ** .55 * (f < HZ * .42) + (pure * np.sin(ph) if k == 1 else 0)
    air = noise(n, 9000) - noise(n, 1800) * .5
    out = out / np.abs(out).max() + breath * air
    env = np.minimum(1, t / attack) ** 1.5 * np.clip((ms / 1000 - t) / (release * ms / 1000), 0, 1) ** 1.4
    return out * env * (1 - trill * (1 - roll)) * loud


def gap(ms):
    return np.zeros(HZ * ms // 1000)


def knock(hz, loud=1, ms=70, ring=.011):
    """A tongue click or a knock on wood: a tiny burst that rings and dies at once."""
    n = HZ * ms // 1000
    t = np.arange(n) / HZ
    s = np.sin(2 * np.pi * hz * t) * np.exp(-t / ring) + .45 * np.sin(2 * np.pi * hz * 2.31 * t) * np.exp(-t / (ring * .4))
    return (s + .25 * noise(n, 6000) * np.exp(-t / .002)) * np.minimum(1, t / .0008) * loud


def purr(ms, start_hz, end_hz, tone, loud=.5):
    """A run of soft clicks, close enough together to rattle."""
    n = HZ * ms // 1000
    out, at = np.zeros(n + HZ), 0
    while at < n:
        k = knock(tone * rng.uniform(.93, 1.07), loud * np.sin(np.pi * (at / n * .9 + .08)) ** .6, 40, .006)
        out[at:at + len(k)] += k
        at += int(HZ / (start_hz + (end_hz - start_hz) * at / n))
    return out[:n]


def hum(ms, a, b, loud=1, mouth="mu", **k):
    return syl(ms, [(0, a), (1, b)], [(0, mouth[0]), (1, mouth[-1])], loud, **{"release": .45, **k})


def hoot(ms, a, b, loud=1):
    return syl(ms, [(0, a), (.3, (a + b) / 2 * 1.04), (1, b)], [(0, "u"), (1, "u")], loud, breath=.07, attack=.035, release=.6, pure=1.1)


brr = dict(trill=.8, breath=.05, release=.3)
STYLES = {
    # A laid-back little animal: low hums, grunts and "brrp"s with its mouth mostly shut
    "critter": {
        "ask": (.95, [hum(190, 270, 330, .85, **brr), gap(35), hum(170, 310, 440, 1)]),                      # "brrp, hm?"
        "done": (.85, [hum(100, 320, 330, .85), gap(45), hum(190, 400, 370, 1)]),                            # "mm-hm"
        "fail": (.85, [hum(360, 310, 205, 1, "um", trill=.6, trill_hz=22, breath=.06)]),                     # "hrrm"
        "tap": (.30, [knock(900)]),
        "sent": (.7, [hum(95, 310, 410)]),                                                                   # "hup"
        "deny": (.75, [hum(95, 300, 285, 1, "mm"), gap(45), hum(140, 245, 220, .95, "mm")]),                 # "nuh-uh"
        "recon": (0, []),                                                                                    # the mic is about to open
        "recoff": (.5, [hum(80, 330, 360, 1, "mm")]),
        "nap": (.7, [hum(560, 340, 210, 1, "um", breath=.12, attack=.06, release=.7)]),                      # a long "hmmm"
        "wake": (.8, [hum(230, 265, 390, 1, **brr)]),                                                        # "brrp"
        "dizzy": (.8, [syl(620, [(0, 380), (1, 240)], [(0, "u"), (.35, "a"), (.7, "u"), (1, "m")], 1, vib=.11, vib_hz=7)])},
    # No voice at all: tongue clicks, knocks and a dry purr
    "clicks": {
        "ask": (.95, [knock(850), gap(35), knock(850), gap(110), knock(1300, 1, 110, .016)]),
        "done": (.85, [knock(800, .8), gap(20), knock(1050, .9), gap(20), knock(1350, 1), gap(60), purr(260, 30, 24, 900, .5)]),
        "fail": (.85, [knock(900), gap(50), knock(720, .9), gap(100), knock(560, .8, 120, .02)]),
        "tap": (.35, [knock(1200)]),
        "sent": (.7, [knock(850, .8, 60), knock(1250)]),
        "deny": (.8, [knock(640), gap(50), knock(640, .9)]),
        "recon": (0, []),
        "recoff": (.5, [knock(1000)]),
        "nap": (.6, [purr(900, 30, 9, 760, 1)]),
        "wake": (.7, [purr(300, 14, 38, 900, .8), knock(1250)]),
        "dizzy": (.8, [np.concatenate([knock(h, 1, 62) for h in (1300, 800, 1150, 700, 1000, 620, 850, 560)])])},
    # Soft, round, low hoots
    "owl": {
        "ask": (.9, [hoot(150, 390, 390, .8), gap(70), hoot(260, 400, 490)]),
        "done": (.8, [hoot(100, 400, 410, .8), gap(40), hoot(100, 400, 410, .8), gap(40), hoot(230, 480, 460)]),
        "fail": (.8, [hoot(480, 430, 300)]),
        "tap": (.25, [hoot(60, 430, 440)]),
        "sent": (.65, [hoot(130, 400, 490)]),
        "deny": (.7, [hoot(120, 350, 340), gap(50), hoot(180, 310, 300)]),
        "recon": (0, []),
        "recoff": (.45, [hoot(100, 420, 430)]),
        "nap": (.6, [hoot(320, 420, 390), gap(160), hoot(520, 370, 310, .7)]),
        "wake": (.7, [hoot(110, 370, 390, .8), gap(30), hoot(180, 420, 500)]),
        "dizzy": (.75, [syl(700, [(0, 480), (1, 330)], [(0, "u"), (1, "u")], 1, vib=.12, vib_hz=6, pure=1.1, breath=.06)])},
}


def build(style=STYLE):
    clips = {}
    for name, (level, parts) in STYLES[style].items():
        s = np.concatenate(parts) if parts else np.zeros(0)
        clips[name] = np.round(s / np.abs(s).max() * level * 32000).astype(np.int16) if len(s) else s.astype(np.int16)
    return clips


if __name__ == "__main__":
    clips = build()
    out = ["// Generated by tools/make_sounds.py.", '#include "sounds.h"']
    for name, s in clips.items():
        if len(s):
            out.append("static const int16_t s_%s[] = {%s};" % (name, ",".join(map(str, s))))
        print("%-7s %4d ms" % (name, len(s) * 1000 // HZ))
    out.append("const Sound SOUNDS[] = {%s};" % ", ".join("{s_%s, %d}" % (n, len(s)) if len(s) else "{nullptr, 0}" for n, s in clips.items()))
    open(ROOT + "/firmware/lib/buddy/src/sounds.cpp", "w").write("\n".join(out) + "\n")
    print(sum(map(len, clips.values())) * 2 // 1024, "KB of flash")
