#!/bin/bash
# Write the compiler a Unix program's own `configure` is given: it makes programs for leanos, with
# musl, ncurses and the runtime, so configure finds out what is there.
# Usage: LLVM=DIR LD=LINKER tools/configure-cc.sh FILE
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cat > "$1" <<CC
#!/bin/bash
# the compiler configure is given: links with musl, ncurses and the runtime
flags="--target=aarch64-none-elf -ffreestanding -nostdinc -fno-pic -w -I$root/build/musl/include -I$root/third_party/ncurses/generated"
for a; do case \$a in -c|-E|-S|--version|-v|-V) exec "$LLVM/clang" \$flags "\$@" ;; esac; done
out=a.out in=() pass=()
while [ \$# -gt 0 ]; do
  case \$1 in -o) out=\$2; shift ;; *.c|*.o) in+=("\$1") ;; -l*|-L*|-Wl*) ;; *) pass+=("\$1") ;; esac
  shift
done
"$LLVM/clang" \$flags -r -nostdlib -fuse-ld="$LD" \${pass[@]+"\${pass[@]}"} "\${in[@]}" -o "\$out.o" || exit 1
"$LD" -T "$root/user/posix/posix.ld" "\$out.o" "$root/build/posix/leanos.o" "$root/build/ncurses/libncurses.a" "$root/build/musl/libc.a" -o "\$out"
CC
chmod +x "$1"
