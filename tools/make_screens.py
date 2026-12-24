"""Renders the README's screenshots into docs/screens.

    .venv/bin/python tools/make_screens.py
"""
import os
import subprocess
import sys

from PIL import Image

os.chdir(os.path.join(os.path.dirname(os.path.realpath(__file__)), ".."))
os.makedirs("build", exist_ok=True)
os.makedirs("docs/screens", exist_ok=True)
subprocess.run([sys.executable, "tools/make_fonts.py", "8"], check=True)
lib = "firmware/lib/buddy/src/"
subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Isim", "-Ifirmware/.pio/libdeps/cardputer-adv/ArduinoJson/src", "-o", "build/screens",
                "sim/screens.cpp", "sim/gfx_hd.cpp", "build/fonts_hd.cpp", *[lib + f + ".cpp" for f in ("fonts", "pet", "ui")]], check=True)
raw = subprocess.run(["build/screens"], check=True, capture_output=True).stdout
size = (1920, 1080)
n = size[0] * size[1] * 2
for i, name in enumerate(("crew", "approve", "question", "talk", "read", "start")):
    im = Image.frombytes("RGB", size, raw[i * n:(i + 1) * n], "raw", "BGR;16")
    im.resize((960, 540), Image.LANCZOS).save("docs/screens/%s.png" % name, optimize=True)
