#!/bin/bash
# Make third_party/ncurses/generated, the files ncurses' own build writes for one system, for
# C programs on leanos. The build does not run this: only a new ncurses, or a change to
# user/posix/leanos.ti, needs it. ncurses' configure tries this system's compiler and libc
# (musl); its tic and infocmp, built for this computer, compile the terminal's description in.
# Usage: LLVM=DIR LD=LINKER tools/ncurses-config.sh UNPACKED-NCURSES HOST-BUILD WORK-DIR
#   HOST-BUILD: where that ncurses was configured and built for this computer (progs/tic)
set -eu
cd "$(dirname "$0")/.."
root=$PWD src=$1 host=$2 work=$3
mkdir -p "$work"
cat > "$work/cc" <<CC
#!/bin/bash
# the compiler configure is given: links with musl and the runtime
flags="--target=aarch64-none-elf -ffreestanding -nostdinc -fno-pic -w -I$root/build/musl/include"
for a; do case \$a in -c|-E|-S|--version|-v|-V) exec "$LLVM/clang" \$flags "\$@" ;; esac; done
out=a.out in=() pass=()
while [ \$# -gt 0 ]; do
  case \$1 in -o) out=\$2; shift ;; *.c|*.o) in+=("\$1") ;; -l*|-L*) ;; *) pass+=("\$1") ;; esac
  shift
done
"$LLVM/clang" \$flags -r -nostdlib -fuse-ld="$LD" \${pass[@]+"\${pass[@]}"} "\${in[@]}" -o "\$out.o" || exit 1
"$LD" -T "$root/user/posix/posix.ld" "\$out.o" "$root/build/posix/leanos.o" "$root/build/musl/libc.a" -o "\$out"
CC
chmod +x "$work/cc"
cd "$work"
CC=$work/cc AR=$LLVM/llvm-ar RANLIB=$LLVM/llvm-ranlib "$src/configure" --host=aarch64-unknown-linux-musl \
  --build="$("$src/config.guess")" --with-build-cc=cc --disable-widec --without-ada --without-cxx --without-cxx-binding \
  --without-manpages --without-tests --without-progs --without-debug --with-normal --without-shared \
  --disable-database --disable-termcap --disable-home-terminfo --without-gpm --without-dlsym \
  --disable-tic-depends --disable-stripping --with-fallbacks=leanos --with-tic-path="$host/progs/tic" \
  --with-infocmp-path="$host/progs/infocmp" --with-terminfo-dirs= --with-default-terminfo-dir=/ > configure.log 2>&1
sed "s|^TERMINFO_SRC.*|TERMINFO_SRC = $root/user/posix/leanos.ti|; s|\$(tinfo)/MKfallback.sh \$(TERMINFO) \$(TERMINFO_SRC)|\$(tinfo)/MKfallback.sh x $root/user/posix/leanos.ti|" \
  ncurses/Makefile > ncurses/Makefile.new
make -C include > make.log 2>&1
make -C ncurses -f Makefile.new sources >> make.log 2>&1
to=$root/third_party/ncurses/generated
mkdir -p "$to"
for f in include/{curses,hashsize,ncurses_cfg,ncurses_def,ncurses_dll,parametrized,term,termcap,unctrl}.h ncurses/init_keytry.h \
  ncurses/{codes,comp_captab,comp_userdefs,expanded,fallback,lib_gen,lib_keyname,names,unctrl}.c; do
  sed "s|$src/||g" "$f" > "$to/$(basename "$f")"           # its comments name where it was unpacked
done
