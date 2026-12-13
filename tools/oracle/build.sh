#!/bin/sh
# Builds tools/oracle's probes against extern/vf2-recomp's machine. Output: build/oracle/ (ignored by git).
# Needs the submodule (git submodule update --init --recursive) and a C++20 compiler.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
fork="$root/extern/vf2-recomp"
mkdir -p "$root/build/oracle"
make -C "$fork" -j"$(sysctl -n hw.ncpu 2>/dev/null || nproc)" build/bin/vf2run >/dev/null   # builds the machine's objects
objs=$(ls "$fork"/build/obj/src/machine/*.o "$fork"/build/obj/src/host/romset.o "$fork"/build/obj/src/host/input_script.o \
	"$fork"/build/obj/src/host/stb_image_impl.o "$fork"/build/obj/src/core/*.o "$fork"/build/obj/src/rec/*.o \
	"$fork"/build/obj/third_party/mame/i960/*.o "$fork"/build/obj/third_party/mame/m68000/*.o \
	"$fork"/build/obj/third_party/sljit/*.o)
for tool in pose_probe pose_bake tex_dump move_log; do
	c++ -std=c++20 -O2 -Wall -Wno-unused-variable -I"$fork/src/core/shim_include" \
		"$here/$tool.cpp" $objs -o "$root/build/oracle/$tool" -lz
done
echo "built: $root/build/oracle/"
