#!/bin/sh
# Offline physics test (a fake game, not SWAT 3): builds a 32-bit Linux program from rag.cpp and
# tests/harness.cpp, runs the scenarios and draws the poses (needs python3 + matplotlib).
set -e
cd "$(dirname "$0")"
mkdir -p out
clang -m32 -O1 -ffreestanding -fno-builtin -nostdlib -static -fno-pic -fno-pie -no-pie -fno-exceptions -fno-rtti \
  -fno-threadsafe-statics -fno-stack-protector -fno-math-errno -msse2 -mfpmath=sse -DRAG_HARNESS -std=c++17 -w \
  harness.cpp ../src/rag.cpp -o out/harness
for s in 0 1 2 3 4 5; do ./out/harness $s out/s$s.bin $DBG; done
python3 plot.py out
