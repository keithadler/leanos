#!/bin/bash
# Make third_party/dropbear from an unpacked Dropbear: the files its client (dbclient) and
# dropbearkey are built from, unchanged, and generated/config.h, what its own configure writes. The
# build does not run this: only a new Dropbear, or a change to the options, needs it.
# Usage: LLVM=DIR LD=LINKER tools/dropbear-config.sh UNPACKED-DROPBEAR WORK-DIR (empty, or its own from before)
set -eu
cd "$(dirname "$0")/.."
root=$PWD src=$1 work=$2 to=$PWD/third_party/dropbear
mkdir -p "$work"
tools/configure-cc.sh "$work/cc"
cd "$work"
[ -f config.h ] || CC=$work/cc "$src/configure" --build=x86_64-pc-linux-gnu --host=aarch64-unknown-linux-musl --disable-zlib --disable-pam \
  --disable-syslog --disable-lastlog --disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx --disable-harden \
  --enable-bundled-libtom > configure.log 2>&1 || { tail -5 configure.log; exit 1; }
cp "$root/user/posix/dropbear/localoptions.h" .
"$src/src/ifndef_wrapper.sh" < "$src/src/default_options.h" > default_options_guard.h
rm -rf "$to"
mkdir -p "$to/generated"
cp config.h default_options_guard.h "$to/generated/"
cp "$src/LICENSE" "$to/"
flags="--target=aarch64-none-elf -ffreestanding -nostdinc -w -Oz -ffunction-sections -fdata-sections -DLOCALOPTIONS_H_EXISTS=1 -DDROPBEAR_CLIENT
  -I$root/build/musl/include -I$work -I$src/src -I$src/libtomcrypt/src/headers -I$src/libtommath"
list() { sed -n "/^$1=/,/[^\\\\]\$/p" "$src/Makefile.in" | grep -oE '[a-z0-9_-]+\.o' | sed 's/\.o//'; }
names=$( { list _COMMONOBJS; list _CLISVROBJS; list _CLIOBJS; list _KEYOBJS; } | sort -u)
mkdir -p o tom
"$LLVM/clang" $flags -c "$root/user/posix/dropbear/port.c" -o port.o
rm -f o/* tom/* tom.a
echo "$names" | xargs -P3 -I% "$LLVM/clang" $flags -c "$src/src/%.c" -o "o/%.o"
# of the two libraries, only the files the client and dropbearkey take from them
export LLVM src flags
(cd "$src" && find libtomcrypt/src libtommath -name '*.c' ! -path '*/demo*' ! -path '*etc/*') |
  xargs -P3 -I% sh -c '"$LLVM/clang" $flags -DLTC_SOURCE -c "$src/$1" -o "tom/$(echo "$1" | tr / +).o" || true' - % 2> tom.log
"$LLVM/llvm-ar" rcs tom.a tom/*.o
used() { "$LD" -T "$root/user/posix/posix.ld" --trace "$@" tom.a port.o "$root/build/posix/leanos.o" "$root/build/musl/libc.a" -o prog | grep -oE 'libtom[^)]*\.c' | tr + /; }
mv o/dropbearkey.o .
used o/*.o > used
mv o/cli-main.o .
used $(ls o/*.o | grep -v '/cli-') dropbearkey.o >> used
{ sort -u used; for n in $names; do echo "src/$n.c"; done; } > want
# and the headers they include
cd "$src"
ls src/*.h libtommath/*.h libtomcrypt/src/headers/*.h >> "$work/want"
# aes.c includes its tables
echo libtomcrypt/src/ciphers/aes/aes_tab.c >> "$work/want"
sort -u "$work/want" | while read -r f; do mkdir -p "$to/$(dirname "$f")"; cp "$f" "$to/$f"; done
cp libtomcrypt/LICENSE "$to/libtomcrypt/"; cp libtommath/LICENSE "$to/libtommath/"
sort -u "$work/used" > "$to/generated/libtom.txt"
