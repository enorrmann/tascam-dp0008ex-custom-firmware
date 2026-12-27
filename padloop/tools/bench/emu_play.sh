#!/bin/sh
# PADLOOP tools/bench/emu_play.sh [SECS]: the image (out/padloop.101) on the emulated unit (emu/out/dp8) with a card
# holding mkkit.py's kit (loaded by ~18 s on the emulated 512-byte-cluster card: AT=10): pads played, A7 / A8
# streamed, a roll, then 17-20 s a hit every 60 ms (16 voices, stealing); the CPU per function from $PROF (default 17)
# s on.
# Prints the kernel log's PADLOOP lines, the load, the audio peak; keeps out.wav and lcd.png in $KEEP (default
# ./emu_out).  README.md.  The DSP is not emulated (no send effects, the return silent): the CPU's share only.
# AT=N: the key times N s later (the import of a slow card).
# SD: a card with the kit loaded already (a run's sd.img): AT=0, 25 s less.
# IMG / ELF: another image and its ELF (a CHECK=1 build: make image CHECK=1 B=build_chk IMAGE=build_chk/check.101).
set -e
H=$(cd "$(dirname "$0")" && pwd)
P=$H/../..
E=$P/../emu
K=${KEEP:-$PWD/emu_out}
mkdir -p "$K"
make -s -C "$E" out/dp8
rm -rf "$K/sdroot"
# SR=22050: the half-rate build (build22/, out/padloop22.101, its folder /PADLOOP22)
if [ "${SR:-44100}" = 22050 ]; then BD=build22 OIMG=out/padloop22.101 PLDIR=PADLOOP22; else BD=build OIMG=out/padloop.101 PLDIR=PADLOOP; fi
export PLDIR
if [ -n "$SD" ]; then cp "$SD" "$K/sd.img"; else   # SD: a card whose kit is loaded already (a run's sd.img): AT=0
python3 "$H/mkkit.py" "$K/sdroot"
python3 "$E/tools/mkfat.py" "$K/sd.img" "$K/sdroot" > /dev/null
fi
# AT: seconds added to every key time (the kit's import takes longer than the 9.5 s below on a slow card)
# AT: the kit loads later at 44.1 kHz (the emulated card is slow; its files twice the size)
if [ "${SR:-44100}" = 22050 ]; then A=${AT:-0}; else A=${AT:-25}; fi
S=${1:-$((21 + A - 0))}
LC_ALL=C awk -v a="$A" '{ $1 = sprintf("%.2f", $1 + a); print }' > "$K/keys.txt" <<EOK
9.5 lcd $K/lcd_loaded.png
10.0 press REC1 80
10.5 press REC2 80
10.8 press REC7 90
11.0 press REC3 60
11.25 press REC3 60
11.5 press REC1 80
11.6 press REC4 120
12.0 press REC5 80
12.2 press REC8 90
12.5 key REPEAT down
12.5 key REC3 down
13.5 key REC3 up
13.5 key REPEAT up
14.0 press REC6 80
14.2 press REC1 80
14.4 press REC2 80
14.6 press REC1 80
14.8 press REC2 80
15.0 press REC1 80
15.2 press REC2 80
16.0 press REC4 120
17.00 press REC1 30
17.06 press REC2 30
17.12 press REC3 30
17.18 press REC4 30
17.24 press REC5 30
17.30 press REC6 30
17.36 press REC1 30
17.42 press REC2 30
17.48 press REC3 30
17.54 press REC4 30
17.60 press REC5 30
17.66 press REC6 30
17.72 press REC1 30
17.78 press REC2 30
17.84 press REC3 30
17.90 press REC4 30
17.96 press REC5 30
18.02 press REC6 30
18.08 press REC1 30
18.14 press REC2 30
18.20 press REC3 30
18.26 press REC4 30
18.32 press REC5 30
18.38 press REC6 30
18.44 press REC1 30
18.50 press REC2 30
18.56 press REC3 30
18.62 press REC4 30
18.68 press REC5 30
18.74 press REC6 30
18.80 press REC1 30
18.86 press REC2 30
18.92 press REC3 30
18.98 press REC4 30
19.04 press REC5 30
19.10 press REC6 30
19.16 press REC1 30
19.22 press REC2 30
19.28 press REC3 30
19.34 press REC4 30
19.40 press REC5 30
19.46 press REC6 30
19.52 press REC1 30
19.58 press REC2 30
19.64 press REC3 30
19.70 press REC4 30
19.76 press REC5 30
19.82 press REC6 30
19.88 press REC1 30
19.94 press REC2 30
20.00 press REC3 30
EOK
"$E/out/dp8" -s "$S" -d "$K/sd.img" -w -i "$K/keys.txt" -W "$K/out.wav" -L "$K/lcd.png" -k "$K/klog.txt" \
    -e "${ELF:-$P/$BD/pl.elf}" -f 25 -p ${PROF:-$((17 + A))} "${IMG:-$P/$OIMG}" > "$K/stdout.txt" 2> "$K/err.txt" || true
grep -i "panic\|assert\|bootcheck\|bad" "$K/klog.txt" | head -20
grep -i "exception\|fault\|halted" "$K/err.txt" | head
grep -A27 "^profile" "$K/stdout.txt" | head -30
python3 - "$K/out.wav" "$A" <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 2
s = struct.unpack('<%dh' % n, d[:2 * n])
at = float(sys.argv[2])
for a, b in ((0, 9.5), (10, 12), (12.5, 13.5), (14, 16), (16, 17), (17, 21)):
    a, b = (a + at if a else 0), b + at
    x = s[int(2 * 44100 * a):int(2 * 44100 * b)]
    print('%5.1f-%-5.1f s peak %d' % (a, b, max(abs(v) for v in x) if x else 0))
EOP
grep emulated "$K/err.txt"
# the card after the run: the project's files, the CPU.LOG of a LOG=1 image
python3 "$E/tools/mkfat.py" --ls "$K/sd.img" | grep -i "$PLDIR/P00\|CPU.LOG"
python3 "$E/tools/mkfat.py" --get "$K/sd.img" /CPU.LOG "$K/CPU.LOG" > /dev/null 2>&1 && grep " ! \| # " "$K/CPU.LOG" | head -40 || true
