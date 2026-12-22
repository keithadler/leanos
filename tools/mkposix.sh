#!/bin/bash
# Build one C program written for Unix into build/progs/NAME.elf: its sources, the runtime
# (build/posix/leanos.o) and musl, linked by user/posix/posix.ld, which gives it writable
# globals; then made the two pieces that go in its two code runs (user/posix/image.ld).
# With OUT, the program goes there instead, and what it is made from beside it.
# Usage: LLVM=DIR LD=LINKER [OUT=FILE.elf] [LIBS="LIBRARY.a..."] tools/mkposix.sh NAME "COMPILER FLAGS" SOURCE.c...
set -eu
cd "$(dirname "$0")/.."
name=$1 flags=$2
shift 2
elf=${OUT:-build/progs/$name.elf}
out=${OUT:+$(dirname "$OUT")/parts}
out=${out:-build/posix/$name}
mkdir -p "$out" "$(dirname "$elf")"
objects=()
for f in "$@"; do
  o=$out/$(basename "$f" .c).o
  "$LLVM/clang" $flags -c "$f" -o "$o"
  objects+=("$o")
done
pages="-z max-page-size=16 -z common-page-size=16"
"$LD" -T user/posix/posix.ld --gc-sections --icf=all --lto-O2 $pages \
  build/posix/leanos.o "${objects[@]}" ${LIBS:-} build/musl/libc.a -o "$out/linked.elf"
"$LLVM/llvm-objcopy" -O binary -j .first "$out/linked.elf" "$out/first.bin"
"$LLVM/llvm-objcopy" -O binary -j .text -j .data "$out/linked.elf" "$out/more.bin"
printf '.section .first,"ax"\n.global _start\n_start: .incbin "%s"\n.section .more,"ax"\n.incbin "%s"\n' \
  "$out/first.bin" "$out/more.bin" > "$out/image.s"
"$LLVM/clang" --target=aarch64-none-elf -c "$out/image.s" -o "$out/image.o"
"$LD" -T user/posix/image.ld $pages "$out/image.o" -o "$elf"
"$LLVM/llvm-strip" "$elf"
