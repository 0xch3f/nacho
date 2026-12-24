#!/bin/sh
# Builds a simulator program: sim/build.sh shots
cd "$(dirname "$0")/.." && mkdir -p build
exec clang++ -std=c++17 -O2 -Wall -Ifirmware/.pio/libdeps/cardputer-adv/ArduinoJson/src -o build/$1 sim/$1.cpp firmware/lib/buddy/src/*.cpp
