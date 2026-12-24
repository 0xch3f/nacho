"""Renders docs/demo.mp4 (1080p, with Nacho's voice) and docs/demo.gif. Needs ffmpeg and macOS `say`.

    .venv/bin/python tools/make_demo.py
"""
import glob
import os
import subprocess
import sys
import tempfile

import numpy as np

import make_sounds

ROOT = os.path.realpath(os.path.join(os.path.dirname(__file__), ".."))
RATE, FPS = 48000, 60
STEP = RATE // FPS
os.chdir(ROOT)
os.makedirs("build", exist_ok=True)
subprocess.run([sys.executable, "tools/make_fonts.py", "8"], check=True)
lib = "firmware/lib/buddy/src/"
subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Isim", "-Ifirmware/.pio/libdeps/cardputer-adv/ArduinoJson/src", "-o", "build/demo",
                "sim/demo.cpp", "sim/gfx_hd.cpp", "build/fonts_hd.cpp", *[lib + f + ".cpp" for f in ("fonts", "pet", "ui")]], check=True)
clips = list(make_sounds.build().items())
rng = np.random.default_rng(3)
RAW = ["-f", "rawvideo", "-pix_fmt", "rgb565le", "-s", "1920x1080"]


def ffmpeg(*a, **k):
    return subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", *a], **k)


with tempfile.TemporaryDirectory() as d:
    subprocess.run(["say", "-o", d + "/v.aiff", "Also add tests for the empty state."], check=True)
    raw = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", d + "/v.aiff", "-f", "f32le", "-ac", "1", "-ar", str(RATE), "-"], check=True, capture_output=True).stdout
    voice = np.concatenate([np.zeros(RATE * 3 // 10), np.frombuffer(raw, np.float32)])
    env = np.array([np.sqrt(np.mean(voice[i:i + STEP] ** 2)) for i in range(0, len(voice), STEP)])
    open(d + "/voice.txt", "w").write("\n".join("%.3f" % v for v in env / env.max() * .75))
    gif = subprocess.Popen(["build/demo"], stdout=subprocess.PIPE)
    gifenc = ffmpeg(*RAW, "-r", "20", "-i", "-", "-vf", "scale=960:-1:flags=area,split[a][b];[a]palettegen=max_colors=64[p];[b][p]paletteuse=dither=none", "docs/demo.gif", stdin=gif.stdout)
    tour = subprocess.Popen(["build/demo", d + "/cues.txt", d + "/voice.txt"], stdout=subprocess.PIPE)
    enc = ffmpeg(*RAW, "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "14", "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                 "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv", d + "/v.mp4", stdin=tour.stdout)
    assert [p.wait() for p in (tour, enc, gif, gifenc)] == [0, 0, 0, 0]
    cues = [line.split() for line in open(d + "/cues.txt")]
    n = (max(int(c[0]) for c in cues) + 4 * FPS) * STEP
    pet, talk = np.zeros(n), np.zeros(n)
    for at, what in cues:
        i = int(at) * STEP
        if what == "voice":
            talk[i:i + len(voice)] = voice / np.abs(voice).max()
            continue
        name, s = clips[int(what)]
        if len(s):                                # a new sound cuts off the old one, and pitch varies a little, as on the device
            hz = make_sounds.HZ * rng.uniform(.95, 1.05)
            s = np.interp(np.arange(int(len(s) * RATE / hz)) * hz / RATE, np.arange(len(s)), s / 32768)
            pet[i:] = 0
            pet[i:i + len(s)] = s[:n - i]
        print("%6.2fs  %s" % (int(at) / FPS, name))
    (pet * .7 + talk * .5).astype(np.float32).tofile(d + "/a.f32")
    assert ffmpeg("-i", d + "/v.mp4", "-f", "f32le", "-ar", str(RATE), "-ac", "1", "-i", d + "/a.f32", "-c:v", "copy", "-c:a", "aac", "-b:a", "192k",
                  "-shortest", "-movflags", "+faststart", "docs/demo.mp4").wait() == 0
