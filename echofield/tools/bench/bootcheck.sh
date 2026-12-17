#!/bin/sh
# core/fxk_check.c, the unit's boot check, under qemu (cfv4e): it passes the C models and catches a wrong loop in
# each stage (bootcheck.c).  Run it after touching fxk_check.c.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
O=${TMPDIR:-/tmp}/efbc.$$
mkdir -p "$O"
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os -I"$R/echofield/core" \
    -o "$O/b" "$R/jt4000/tools/bench/rt.c" "$H/bootcheck.c" "$R/echofield/core/fxk_check.c" -lgcc
qemu-m68k -cpu cfv4e "$O/b"
rm -rf "$O"
