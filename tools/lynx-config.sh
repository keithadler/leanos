#!/bin/bash
# Make third_party/lynx from an unpacked Lynx: the files LeanOS builds, unchanged, and
# generated/, what Lynx's own configure and build write for one system. The build does not run
# this: only a new Lynx, or a change to the options below, needs it.
# Usage: LLVM=DIR LD=LINKER tools/lynx-config.sh UNPACKED-LYNX WORK-DIR (an empty one)
set -eu
cd "$(dirname "$0")/.."
root=$PWD src=$1 work=$2 to=$PWD/third_party/lynx
mkdir -p "$work/inc"
cp third_party/ncurses/generated/curses.h "$work/inc/ncurses.h"
cat > "$work/cc" <<CC
#!/bin/bash
# the compiler configure is given: links with musl, ncurses and the runtime
flags="--target=aarch64-none-elf -ffreestanding -nostdinc -fno-pic -w -I$root/build/musl/include -I$root/third_party/ncurses/generated -I$work/inc"
for a; do case \$a in -c|-E|-S|--version|-v|-V) exec "$LLVM/clang" \$flags "\$@" ;; esac; done
out=a.out in=() pass=()
while [ \$# -gt 0 ]; do
  case \$1 in -o) out=\$2; shift ;; *.c|*.o) in+=("\$1") ;; -l*|-L*|-Wl*) ;; *) pass+=("\$1") ;; esac
  shift
done
"$LLVM/clang" \$flags -r -nostdlib -fuse-ld="$LD" \${pass[@]+"\${pass[@]}"} "\${in[@]}" -o "\$out.o" || exit 1
"$LD" -T "$root/user/posix/posix.ld" "\$out.o" "$root/build/posix/leanos.o" "$root/build/ncurses/libncurses.a" "$root/build/musl/libc.a" -o "\$out"
CC
chmod +x "$work/cc"
cd "$work"
CC=$work/cc CPPFLAGS="-D_GNU_SOURCE" "$src/configure" --build=x86_64-pc-linux-gnu --host=aarch64-unknown-linux-musl --with-build-cc=cc \
  --with-screen=ncurses --with-curses-dir="$work" --with-charsets=us-ascii,iso-8859-1,utf-8,windows-1252 --with-cfg-file=/apps/lynx/lynx.cfg \
  --with-cfg-path=/apps/lynx --without-zlib --without-bzlib --disable-nls --disable-trace --disable-finger --disable-gopher \
  --disable-news --disable-ftp --disable-dired --disable-bibp-urls --disable-file-upload --disable-idna --disable-long-list \
  --disable-rpath-hack --disable-full-paths --disable-cjk --disable-sessions --disable-session-cache --disable-config-info \
  --disable-prettysrc --disable-color-style --disable-externs --disable-menu-options --disable-justify-elts > configure.log 2>&1
make -C src/chrtrans BUILD_CC=cc tables > make.log 2>&1 || { tail -5 make.log; exit 1; }
make cfg_defs.h LYHelp.h >> make.log 2>&1 || { tail -5 make.log; exit 1; }

rm -rf "$to/src" "$to/WWW" "$to/generated"
L=WWW/Library/Implementation
mkdir -p "$to/src/chrtrans" "$to/$L" "$to/generated/chrtrans"
cp "$src"/{COPYING,COPYHEADER,AUTHORS,userdefs.h} "$to/"
cp LYHelp.h cfg_defs.h lynx_cfg.h "$to/generated/"
for f in src/chrtrans/*.h; do sed "s|$src/||g" "$f" > "$to/generated/chrtrans/$(basename "$f")"; done   # their comments name where it was unpacked
cp "$src"/src/chrtrans/{makeuctb.c,*.tbl} "$to/src/chrtrans/"   # what makes them
cp "$src"/src/*.h "$src"/LYMessages_en.h "$to/src/"
cp "$src"/$L/*.h "$to/$L/"
cp "$src"/src/chrtrans/*.h "$to/src/chrtrans/" 2>/dev/null || true
for f in $(grep -oE '^[A-Za-z]+\$o|[A-Za-z]+\$o' "$src/src/makefile.in" | sed 's/\$o//' | sort -u); do [ -f "$src/src/$f.c" ] && cp "$src/src/$f.c" "$to/src/"; done
for f in $(grep -oE '\$\(LOB\)/[A-Za-z]+' "$src/$L/makefile.in" | sed 's/.*\///' | sort -u); do [ -f "$src/$L/$f.c" ] && cp "$src/$L/$f.c" "$to/$L/"; done
# not built: OpenSSL's side of https, and what the options above leave out
rm -f "$to/$L"/{HTTLS,HTWAIS,HTVMSUtils,HTVMS_WaisProt,HTVMS_WaisUI,HTFinger,HTGopher,HTNews,HTFTP,HTDOS}.c \
  "$to/src"/{tidy_tls,Xsystem,LYIcon,mktime,strstr,wcwidth,makeuctb}.c
# and, of the headers, only the ones something includes
cd "$to"
inc="-I$root/build/musl/include -I$root/third_party/ncurses/generated -I$work/inc -I$root/user/posix/lynx"
for f in src/*.c $L/*.c; do
  "$LLVM/clang" --target=aarch64-none-elf -nostdinc -w -MM $inc -DHAVE_CONFIG_H -DUSE_SSL -D_GNU_SOURCE -Igenerated -Igenerated/chrtrans \
    -Isrc -Isrc/chrtrans -I$L -I. "$f"
done | tr ' \\' '\n\n' | grep '\.h$' | sort -u > "$work/used"
find . -name '*.h' | sed 's|^\./||' | while read -r h; do grep -qx "$h" "$work/used" || rm "$h"; done
