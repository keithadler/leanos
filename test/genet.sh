#!/bin/bash
# The Pi 4's Ethernet port, without a Pi: its driver (user/genet.c), the network stack
# (user/netstack.h) and the machine layer's side (arch/genet.c), compiled for this machine and
# run against a model of the controller, its PHY and a small network, with the Lean kernel's
# own `sysEth` deciding every system call (test/genet-sim/sim.c says what is modelled).
set -u
cd "$(dirname "$0")/.."
T=${LEANOS_TEST_DIR:-build/test/genet}
mkdir -p "$T"
fail() { echo "FAIL: $*"; exit 1; }

if command -v xcrun >/dev/null; then CC="xcrun clang"; else CC=$(command -v clang || command -v cc) || fail "no C compiler for the host"; fi
# netstack.h includes user/lib.h, whose system calls are the Pi's: an empty one stands in, and
# sim.c has the few things of it they use.
mkdir -p "$T/inc/user"
cp user/genet.c user/netstack.h "$T/inc/user/"
: > "$T/inc/user/lib.h"
mkdir -p "$T/inc/test/genet-sim" "$T/inc/arch"
cp test/genet-sim/sim.c "$T/inc/test/genet-sim/"
cp arch/genet.h arch/genet.c "$T/inc/arch/"
$CC -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter \
  -fsanitize=undefined,address -fno-sanitize-recover=all \
  -o "$T/genet-sim" "$T/inc/test/genet-sim/sim.c" "$T/inc/arch/genet.c" || fail "the simulator did not compile"
"$T/genet-sim" lake env lean --run test/genet-sim/Oracle.lean
