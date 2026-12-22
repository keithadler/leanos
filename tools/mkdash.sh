#!/bin/bash
# The files dash's own build makes, in the folder given (third_party/dash/src/Makefile.am says how):
# its helpers are C programs and shell scripts that run on this machine.
# Usage: tools/mkdash.sh OUT CLANG
set -eu
cd "$(dirname "$0")/.."
src=$PWD/third_party/dash/src config=$PWD/user/posix/dash/config.h
rm -rf "$1/made" && mkdir -p "$1/made" && cd "$1/made"
sh "$src/mktokens"
# the signals' numbers are leanos's (musl's), not this machine's
{ echo '#include <signal.h>'
  for x in EMT INFO LOST PWR STKFLT RTMIN RTMAX; do echo "#undef SIG$x"; done
  "$2" --target=aarch64-none-elf -nostdinc -I../../musl/include -D_GNU_SOURCE -E -dM -include signal.h -x c /dev/null |
    sed -nE 's/^#define (SIG[A-Z0-9]+|_NSIG) ([0-9]+)$/#undef \1\n#define \1 \2/p'
  printf '#undef NSIG\n#define NSIG _NSIG\n'; } > signals.h
for h in mkinit mksyntax mknodes mksignames; do cc -w -include signals.h -O1 -DBSD=1 -DSHELL -I. -I"$src" "$src/$h.c" -o "$h"; done
"$2" -E -x c -include "$config" -o builtins.def "$src/builtins.def.in"
sh "$src/mkbuiltins" builtins.def
./mksyntax
./mknodes "$src/nodetypes" "$src/nodes.c.pat"
./mksignames
(cd "$src" && ls alias.c arith_yacc.c arith_yylex.c cd.c error.c eval.c exec.c expand.c histedit.c input.c jobs.c \
  mail.c main.c memalloc.c miscbltin.c mystring.c options.c parser.c redir.c show.c trap.c output.c bltin/printf.c \
  system.c bltin/test.c bltin/times.c var.c) | sed "s#^#$src/#" | xargs ./mkinit
rm mkinit mksyntax mknodes mksignames signals.h
