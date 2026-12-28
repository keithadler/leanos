#!/bin/bash
# Build musl (third_party/musl, unchanged) into build/musl: include/, for the programs, and
# libc.a. Two things differ from its own build:
#   - user/posix/arch comes before its arch/aarch64: a system call is a call to
#     user/posix/leanos.c, and long double has double's limits;
#   - it is compiled from a copy in which `long double` reads `double` (user/posix/arch/bits/float.h).
# Usage: tools/mkmusl.sh CLANG AR [JOBS]
set -eu
cd "$(dirname "$0")/.."
CC=$1 AR=$2 JOBS=${3:-3}
M=third_party/musl O=build/musl
mkdir -p "$O/obj" "$O/include/bits" "$O/internal"
cp -R "$M/src" "$M/arch" "$O/"
cp -R "$M/include/." "$O/include/"
# the public headers: the generic ones, this processor's over them, ours over both
cp "$M"/arch/generic/bits/*.h "$O/include/bits/"
cp "$M"/arch/aarch64/bits/*.h "$O/include/bits/"
sed -f "$M/tools/mkalltypes.sed" "$M/arch/aarch64/bits/alltypes.h.in" "$M/include/alltypes.h.in" > "$O/include/bits/alltypes.h"
cp "$M/arch/aarch64/bits/syscall.h.in" "$O/include/bits/syscall.h"
sed -n 's/__NR_/SYS_/p' < "$M/arch/aarch64/bits/syscall.h.in" >> "$O/include/bits/syscall.h"
cp user/posix/arch/bits/float.h "$O/include/bits/"
cp user/posix/arch/syscall_arch.h "$O/arch/aarch64/"
cp user/posix/arch/bits/float.h "$O/arch/aarch64/bits/"      # its own sources look here first
printf '#define VERSION "%s"\n' "$(cat "$M/VERSION")" > "$O/internal/version.h"
find "$O/include" "$O/src" "$O/arch" -name '*.h' -o -name '*.c' | tr '\n' '\0' |
  xargs -0 perl -pi -e 's/\blong double\b/double/g; s/\b((?:0x[0-9a-f]*\.?[0-9a-f]*p[-+]?\d+)|(?:\d+\.\d*(?:e[-+]?\d+)?)|(?:\d+e[-+]?\d+))L\b/$1/gi'
FLAGS="--target=aarch64-none-elf -std=c99 -ffreestanding -nostdinc -Oz -fno-pic -fno-stack-protector \
  -mno-outline-atomics -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -w \
  -D_XOPEN_SOURCE=700 -I$O/arch/aarch64 -I$O/src/include -I$O/src/internal -I$O/internal -I$O/include"
# An assembly version for this processor stands in for the C one of the same name.
list=$O/files
: > "$list"
for f in $(cd "$O/src" && find . -name '*.c' -path './*/*.c' ! -path './*/*/*' | sort) \
         ./malloc/oldmalloc/malloc.c ./malloc/oldmalloc/aligned_alloc.c ./malloc/oldmalloc/malloc_usable_size.c; do
  d=$(dirname "$f") b=$(basename "$f" .c)
  [ -e "$O/src/$d/aarch64/$b.s" ] || [ -e "$O/src/$d/aarch64/$b.S" ] || [ -e "$O/src/$d/aarch64/$b.c" ] || echo "$f" >> "$list"
done
(cd "$O/src" && find . -path './*/aarch64/*' \( -name '*.s' -o -name '*.S' -o -name '*.c' \) | sort) >> "$list"
export CC FLAGS O
tr '\n' '\0' < "$list" | xargs -0 -n 24 -P "$JOBS" bash -c '
  for f; do
    o=$O/obj/$(echo "${f#./}" | tr / _).o
    lto=; case $f in *.c) lto=-flto ;; esac
    "$CC" $FLAGS $lto -c "$O/src/$f" -o "$o" || { echo "musl: $f does not build"; exit 255; }
  done' _
# exactly the objects of this list, whatever an earlier build left beside them
sed "s|^\./||; s|/|_|g; s|^|$O/obj/|; s|\$|.o|" "$list" > "$O/objects"
"$AR" rcs "$O/libc.a" "@$O/objects"
echo "musl $(cat "$M/VERSION"): $(wc -l < "$list" | tr -d ' ') files, build/musl/libc.a"
