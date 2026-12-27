#!/bin/sh
# PADLOOP tools/bench/emu_import.sh [SECS]: the import menu on the emulated unit (emu/out/dp8), mkkit.py's card.
# Once the kit is loaded (AT s, default 30): UTILITY, IMPORT/EXPORT, IMPORT SAMPLE, pad A1 as its destination, /IMP.WAV
# picked, "replace" confirmed (8 s stereo 48 kHz 24-bit: the sinc).  The import runs in the background (ui/bgimp.c)
# while pads A2..A6 are played: the audio must go on (peak per second printed), and A1 must then hold the new S*.WAV.
# The LCD at each step (stepN.png), the CPU.LOG's events (LOG=1 image).  KEEP: where the files stay (default ./emu_imp).
# IMG / ELF: another image and its ELF.  SD: a card with the kit loaded (AT=6: 24 s less).  README.md.
set -e
H=$(cd "$(dirname "$0")" && pwd)
P=$H/../..
E=$P/../emu
K=${KEEP:-$PWD/emu_imp}
# AT: the kit loads later at 44.1 kHz (the emulated card is slow; its files twice the size)
if [ "${SR:-44100}" = 22050 ]; then A=${AT:-20}; else A=${AT:-30}; fi
S=${1:-$((20 + A))}
mkdir -p "$K"
make -s -C "$E" out/dp8
rm -rf "$K/sdroot"
# SR=22050: the half-rate build (build22/, out/padloop22.101, its folder /PADLOOP22)
if [ "${SR:-44100}" = 22050 ]; then BD=build22 OIMG=out/padloop22.101 PLDIR=PADLOOP22; else BD=build OIMG=out/padloop.101 PLDIR=PADLOOP; fi
export PLDIR
if [ -n "$SD" ]; then cp "$SD" "$K/sd.img"; else   # SD: a card whose kit is loaded already (a run's sd.img): AT=6
python3 "$H/mkkit.py" "$K/sdroot"
python3 "$E/tools/mkfat.py" "$K/sd.img" "$K/sdroot" > /dev/null
fi
LC_ALL=C awk -v a="$A" '{ $1 = sprintf("%.2f", $1 + a); print }' > "$K/keys.txt" <<EOK
0.0 press MENU 80
0.4 lcd $K/step1.png
0.6 jog 3
0.9 press F4 80
1.3 lcd $K/step2.png
1.5 press F4 80
1.9 lcd $K/step3.png
2.1 press REC1 80
2.6 jog 1
3.4 lcd $K/step4.png
3.6 press F4 80
4.0 lcd $K/step5.png
4.2 press F4 80
4.8 lcd $K/step6.png
6.0 press REC2 80
6.5 press REC3 80
7.0 press REC4 80
7.5 press REC5 80
8.0 press REC6 80
8.5 lcd $K/step7.png
9.0 press REC2 80
9.5 press REC3 80
10.0 press REC4 80
10.5 press REC5 80
11.0 press REC6 80
11.5 lcd $K/step8.png
13.0 lcd $K/step9.png
16.0 lcd $K/step10.png
16.5 press REC1 80
17.0 lcd $K/step11.png
EOK
"$E/out/dp8" -s "$S" -d "$K/sd.img" -w -i "$K/keys.txt" -W "$K/out.wav" -L "$K/lcd.png" -k "$K/klog.txt" \
    -e "${ELF:-$P/$BD/pl.elf}" "${IMG:-$P/$OIMG}" > "$K/stdout.txt" 2> "$K/err.txt" || true
grep -i "exception\|fault\|halted\|panic" "$K/err.txt" "$K/klog.txt" | head
python3 - "$K/out.wav" "$A" "$S" <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 2
s = struct.unpack('<%dh' % n, d[:2 * n])
a0, end = float(sys.argv[2]), int(float(sys.argv[3]))
print('peak per second from the import on:', ' '.join('%d' % max(abs(v) for v in s[2 * 44100 * t:2 * 44100 * (t + 1)] or [0])
      for t in range(int(a0), end)))
EOP
grep emulated "$K/err.txt"
python3 "$E/tools/mkfat.py" --ls "$K/sd.img" | grep -i "$PLDIR/P00/S\|part\|CPU.LOG"
python3 "$E/tools/mkfat.py" --get "$K/sd.img" /CPU.LOG "$K/CPU.LOG" > /dev/null 2>&1 && grep " ! \| # " "$K/CPU.LOG" | cut -c1-200 | head -40 || true
