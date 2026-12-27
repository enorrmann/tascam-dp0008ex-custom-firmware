#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/chipcal.sh CHIP_FILE [dp8 options]: runs usbprobe (../usbprobe/out/usbprobe.101) in the emulator,
# takes the same file off the card image and compares it with the chip's (from the unit's card):
# ../usbprobe/tools/calcmp.py, the figures off by more than 5 % marked. README.md "Calibration against the chip".
# CHIP_FILE: EMUCAL.TXT (/USBPROBE/EMUCAL.TXT, the CPU's micro-benchmarks) or RTBENCH.TXT (/RTBENCH.TXT, the
# kernel's costs: interrupts, the tick, task switches; ../usbprobe/README.md "Kernel costs"), by its name.
set -e
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/.." && pwd)
top=$(cd "$emu/.." && pwd)
chip=$1
[ -f "$chip" ] || { echo "usage: chipcal.sh CHIP_EMUCAL.TXT|CHIP_RTBENCH.TXT [dp8 options]"; exit 2; }
shift
case $(basename "$chip" | tr a-z A-Z) in
*RTBENCH*) want=/RTBENCH.TXT secs=30 ;;      # after EMUCAL (~9 s from power on), ~7 s
*)         want=/USBPROBE/EMUCAL.TXT secs=10 ;;
esac
img=${TMPDIR:-/tmp}/chipcal.$$.img
root=${TMPDIR:-/tmp}/chipcal.$$.root
trap 'rm -rf "$img" "$root"' EXIT
mkdir -p "$root"
make -s -C "$emu" out/dp8
[ -f "$top/usbprobe/out/usbprobe.101" ] || make -s -C "$top/usbprobe" image
python3 "$emu/tools/mkfat.py" "$img" "$root" > /dev/null
"$emu/out/dp8" -s $secs -w -d "$img" "$@" "$top/usbprobe/out/usbprobe.101" > /dev/null
python3 "$emu/tools/mkfat.py" --get "$img" $want "$root/emu.txt"
python3 "$top/usbprobe/tools/calcmp.py" "$chip" "$root/emu.txt" --all
