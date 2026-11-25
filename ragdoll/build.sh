#!/bin/sh
# Builds dsound.dll (32-bit) with the toolchain from tools/setup-toolchain.sh.
set -e
cd "$(dirname "$0")"
W=/home/claude/deps/wcc; L=/home/claude/deps/sysroot32/lib; RT=/home/claude/deps/rt
[ -x $W ] || sh ../tools/setup-toolchain.sh
mkdir -p build
OBJS=""
for f in src/*.cpp; do
  o=build/$(basename $f .cpp).o
  $W -O2 -std=c++17 -Wall -Wno-unused-function -Wno-missing-braces -fno-builtin -Isrc -c $f -o $o
  OBJS="$OBJS $o"
done
clang --target=i686-w64-windows-gnu -fuse-ld=lld -nostdlib -shared -o build/dsound.dll $OBJS $RT/cxx.o $RT/rt.o \
  dsound.def -L$L -lkernel32 -lmsvcrt -Wl,--entry,_DllMainCRTStartup@12 -Wl,--kill-at 2>&1
echo "built build/dsound.dll"
