#!/bin/bash
# Build one C program written for Unix into build/progs/NAME.elf: its sources, the runtime
# (build/posix/leanos.o) and musl, linked by user/posix/posix.ld, which gives it writable
# globals; then made one flat piece, which user/user.ld takes as it takes any program.
# Usage: LLVM=DIR LD=LINKER tools/mkposix.sh NAME "COMPILER FLAGS" SOURCE.c...
set -eu
cd "$(dirname "$0")/.."
name=$1 flags=$2
shift 2
out=build/posix/$name
mkdir -p "$out" build/progs
objects=()
for f in "$@"; do
  o=$out/$(basename "$f" .c).o
  "$LLVM/clang" $flags -c "$f" -o "$o"
  objects+=("$o")
done
pages="-z max-page-size=16 -z common-page-size=16"
"$LD" -T user/posix/posix.ld --gc-sections --icf=all --lto-O2 $pages \
  build/posix/leanos.o "${objects[@]}" build/musl/libc.a -o "$out/linked.elf"
"$LLVM/llvm-objcopy" -O binary "$out/linked.elf" "$out/flat.bin"
printf '.section .text.start,"ax"\n.global _start\n_start: .incbin "%s"\n' "$out/flat.bin" > "$out/flat.s"
"$LLVM/clang" --target=aarch64-none-elf -c "$out/flat.s" -o "$out/flat.o"
"$LD" -T user/user.ld $pages "$out/flat.o" -o "build/progs/$name.elf"
"$LLVM/llvm-strip" "build/progs/$name.elf"
