#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/check.sh: the emulator's checks (README.md "Checks"): the core against qemu (integer ISA) and emacsim (EMAC),
# SLOOP's render against its native build (sample for sample), the firmware's own boot check, the calibration table,
# and the full system: SLOOP's .101 booting with an SD card, keys played (tools/smoke.sh; another image: check.sh X.101).
set -e
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"
TMPDIR=${TMPDIR:-/tmp}
export TMPDIR
make -s
echo "== 1. integer ISA against qemu-m68k (random cases)"
tools/difftest/run.sh 3 1000 16
echo "== 2. EMAC against emacsim (random cases)"
tools/difftest/emac.sh 2 400 12
echo "== 3. the firmware's boot check on the emulated chip (sloop: slk_select)"
l=$(out/slbench -l | head -1)
echo "  $l"
case "$l" in *"emac, cfint ok"*) echo "  boot check: ok" ;; *) echo "  boot check: FAILED"; exit 1 ;; esac
echo "== 4. SLOOP's render: emulated chip against the native build"
tools/native/cmp.sh
echo "== 5. cycles: the boot probe and the engines against the chip's CPU.LOG"
tools/calibrate.sh
echo "== 6. the full system: the .101 boots, the SD card, the LCD, keys to sound"
tools/smoke.sh ${1:+"$1"}
echo "check: done"
