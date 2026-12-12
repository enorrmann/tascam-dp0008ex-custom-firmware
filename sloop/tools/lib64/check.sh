#!/bin/sh
# port/lib64.c (the 64-bit arithmetic gcc calls on the unit) against the PC's 64-bit C, renamed so the PC's own
# libgcc stays in place.  Run it after touching lib64.c.
set -e
H=$(cd "$(dirname "$0")" && pwd)
O=${TMPDIR:-/tmp}/lib64.$$
mkdir -p "$O"
gcc -O2 -w -D__udivmoddi4=t_udivmoddi4 -D__udivdi3=t_udivdi3 -D__umoddi3=t_umoddi3 -D__divdi3=t_divdi3 \
    -D__moddi3=t_moddi3 -D__muldi3=t_muldi3 -I"$H/../../../drum_machine/kernel/dsplib" -o "$O/c" "$H/check.c" "$H/../../port/lib64.c"
"$O/c"
rm -rf "$O"
