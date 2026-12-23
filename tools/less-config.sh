#!/bin/bash
# Make third_party/less from an unpacked less: the files it is built from, unchanged, and
# generated/defines.h, what its own configure writes. The build does not run this: only a new
# less, or a change to the options below, needs it.
# Usage: LLVM=DIR LD=LINKER tools/less-config.sh UNPACKED-LESS WORK-DIR (an empty one)
set -eu
cd "$(dirname "$0")/.."
root=$PWD src=$1 work=$2 to=$PWD/third_party/less
mkdir -p "$work"
tools/configure-cc.sh "$work/cc"
cd "$work"
CC=$work/cc CPPFLAGS="-D_GNU_SOURCE" "$src/configure" --build=x86_64-pc-linux-gnu --host=aarch64-unknown-linux-musl \
  --with-regex=posix --with-editor=kilo --with-secure=no > configure.log 2>&1 || { tail -5 configure.log; exit 1; }
rm -rf "$to"
mkdir -p "$to/generated"
cp defines.h "$to/generated/"
for o in $(sed -n '/^OBJ/,/[^\\]$/p' "$src/Makefile.in" | grep -oE '[a-z_]+\.\$\{O\}' | sed 's/\..*//' | sort -u); do cp "$src/$o.c" "$to/"; done
cp "$src"/*.h "$src"/*.uni "$src"/{LICENSE,README} "$to/"
cp "$src/lessmsg.inc" "$to/" 2>/dev/null || true
rm -f "$to/pckeys.h"
