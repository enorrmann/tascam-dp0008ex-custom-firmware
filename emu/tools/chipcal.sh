#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/chipcal.sh CHIP_EMUCAL.TXT [dp8 options]: runs usbprobe (../usbprobe/out/usbprobe.101) in the emulator,
# takes its /USBPROBE/EMUCAL.TXT off the card image and compares it with the chip's (the same file from the unit's
# card): ../usbprobe/tools/calcmp.py, the figures off by more than 5 % marked. README.md "Calibration against the chip".
set -e
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/.." && pwd)
top=$(cd "$emu/.." && pwd)
chip=$1
[ -f "$chip" ] || { echo "usage: chipcal.sh CHIP_EMUCAL.TXT [dp8 options]"; exit 2; }
shift
img=${TMPDIR:-/tmp}/chipcal.$$.img
root=${TMPDIR:-/tmp}/chipcal.$$.root
trap 'rm -rf "$img" "$root"' EXIT
mkdir -p "$root"
make -s -C "$emu" out/dp8
[ -f "$top/usbprobe/out/usbprobe.101" ] || make -s -C "$top/usbprobe" image
python3 "$emu/tools/mkfat.py" "$img" "$root" > /dev/null
"$emu/out/dp8" -s 10 -w -d "$img" "$@" "$top/usbprobe/out/usbprobe.101" > /dev/null
python3 "$emu/tools/mkfat.py" --get "$img" /USBPROBE/EMUCAL.TXT "$root/EMUCAL.TXT"
python3 "$top/usbprobe/tools/calcmp.py" "$chip" "$root/EMUCAL.TXT" --all
