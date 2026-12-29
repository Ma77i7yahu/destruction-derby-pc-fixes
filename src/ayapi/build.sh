#!/bin/sh
# Builds the replacement AYAPI.DLL (32-bit) with MSYS2 mingw-w64-i686-gcc.
# Output: build/AYAPI.DLL. Copy it next to ../installer/Installer.cs before running ../installer/build.cmd.
# Keep the output name AYAPI.DLL: the linker derives the DLL's image base from it.
export PATH=/mingw32/bin:/g/msys64/mingw32/bin:$PATH
cd "$(dirname "$0")"
mkdir -p build
gcc -O2 -Wall -Wno-unused-function -shared -static-libgcc -o build/AYAPI.DLL ayapi.c \
    -Wl,--enable-stdcall-fixup -Wl,--kill-at -Wl,--disable-dynamicbase -lwinmm -lgdi32 -luser32 -ladvapi32 -l:libz.a "$@"
