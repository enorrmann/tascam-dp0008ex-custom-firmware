#!/bin/sh
# PADLOOP tools/bench/emu_preview.sh [SECS]: the import browser's preview on the emulated unit (emu/out/dp8),
# mkkit.py's card.  Once the kit is loaded (AT s, default 30): UTILITY, IMPORT/EXPORT, IMPORT SAMPLE, pad A1, then
# /IMP.WAV (48 kHz 24-bit stereo: L 220 Hz, R 330 Hz): heard by itself once the jog rests, PLAY from its start again
# (the target pad plays it, its rate made up by pitch + fine), the jog stops it, F3 again, STOP stops it, STOP leaves;
# A1 must be the kick again; then the import (F4 picks it, F4 replaces A1) and A1 played once converted.
# It prints the frequency (zero crossings) and the peak of each phase,
# the LCD at each step (pvNN_*.png) and the CPU.LOG's events in $KEEP (default ./emu_preview).  IMG / ELF: another
# image and its ELF.  SD: a card with the kit loaded (AT=6: 24 s less).  README.md.
set -e
H=$(cd "$(dirname "$0")" && pwd)
P=$H/../..
E=$P/../emu
K=${KEEP:-$PWD/emu_preview}
# AT: the kit loads later at 44.1 kHz (the emulated card is slow; its files twice the size)
if [ "${SR:-44100}" = 22050 ]; then A=${AT:-20}; else A=${AT:-30}; fi
S=${1:-$((34 + A))}
mkdir -p "$K"
rm -f "$K"/pv*.png
make -s -C "$E" out/dp8
rm -rf "$K/sdroot"
# SR=22050: the half-rate build (build22/, out/padloop22.101, its folder /PADLOOP22)
if [ "${SR:-44100}" = 22050 ]; then BD=build22 OIMG=out/padloop22.101 PLDIR=PADLOOP22; else BD=build OIMG=out/padloop.101 PLDIR=PADLOOP; fi
export PLDIR
if [ -n "$SD" ]; then cp "$SD" "$K/sd.img"; else   # SD: a card whose kit is loaded already (a run's sd.img): AT=6
python3 "$H/mkkit.py" "$K/sdroot"
python3 "$E/tools/mkfat.py" "$K/sd.img" "$K/sdroot" > /dev/null
fi
LC_ALL=C awk -v a="$A" -v k="$K" '{ $1 = sprintf("%.2f", $1 + a); gsub("@", k); print }' > "$K/keys.txt" <<'EOK'
0.0 press MENU 80
0.4 jog 3
0.7 press F4 80
1.1 press F4 80
1.5 press REC1 80
2.0 lcd @/pv01_browser.png
2.2 jog 1
3.0 lcd @/pv02_by_itself.png
4.4 press PLAY 80
4.9 lcd @/pv03_playing.png
7.0 jog -1
7.6 lcd @/pv04_moved.png
8.2 jog 1
8.3 press F3 80
10.6 press STOP 80
11.0 lcd @/pv05_stopped.png
11.6 press STOP 80
12.1 lcd @/pv06_left.png
12.6 press REC1 80
14.0 press MENU 80
14.4 jog 3
14.7 press F4 80
15.1 press F4 80
15.5 press REC1 80
16.0 jog 1
17.6 press F4 80
18.1 lcd @/pv07_confirm.png
18.3 press F4 80
18.8 lcd @/pv08_importing.png
31.0 lcd @/pv09_imported.png
31.5 press REC1 1500
EOK
"$E/out/dp8" -s "$S" -d "$K/sd.img" -w -i "$K/keys.txt" -W "$K/out.wav" -L "$K/lcd.png" -k "$K/klog.txt" \
    -e "${ELF:-$P/$BD/pl.elf}" "${IMG:-$P/$OIMG}" > "$K/stdout.txt" 2> "$K/err.txt" || true
grep -i "exception\|fault\|halted\|panic" "$K/err.txt" "$K/klog.txt" | head
python3 - "$K/out.wav" "$A" <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 2
s = struct.unpack('<%dh' % n, d[:2 * n])
a = float(sys.argv[2])
def ph(name, t0, t1):
    i0, i1 = int((a + t0) * 44100), int((a + t1) * 44100)
    for c, cn in ((0, 'L'), (1, 'R')):
        x = s[2 * i0 + c:2 * i1:2]
        pk = max([abs(v) for v in x] or [0])
        zc = sum(1 for i in range(1, len(x)) if (x[i - 1] < 0) != (x[i] < 0))
        hz = zc / 2.0 / ((i1 - i0) / 44100.0) if pk > 50 else 0
        run = gap = 0
        for v in x:                       # the longest quiet run (a voice past the frames read: a hole)
            run = run + 1 if abs(v) < 30 else 0
            gap = max(gap, run)
        print('%-42s %s peak %5d  %6.1f Hz  longest quiet %5.1f ms' % (name, cn, pk, hz, gap / 44.1))
ph('heard by itself: want L 220 R 330', 3.2, 4.2)
ph('PLAY again', 4.9, 6.8)
ph('after the jog: silence', 7.4, 8.1)
ph('F3', 8.9, 10.5)
ph('after STOP: silence', 10.9, 11.6)
ph('A1 after leaving: the kick (not 220)', 12.6, 13.4)
ph('A1 imported: want L 220 R 330', 31.7, 32.9)
EOP
ls "$K"/pv*.png | sed 's|.*/||' | tr '\n' ' '; echo
python3 "$E/tools/mkfat.py" --get "$K/sd.img" /CPU.LOG "$K/CPU.LOG" > /dev/null 2>&1 && grep " ! " "$K/CPU.LOG" | cut -c1-200 | tail -12 || true
