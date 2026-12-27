#!/bin/sh
# PADLOOP tools/bench/emu_ui.sh [SECS]: the panel of MANUAL.md on the emulated unit (emu/out/dp8), mkkit.py's card.
# Once the kit is loaded (AT s, default 30) it goes through the controls one by one and keeps the LCD after each
# (uiNN.png in $KEEP, default ./emu_ui), with the list printed here:
#   TRACK EDIT (the soft keys' other page), PITCH/SPEED, PAN 3 (the cursor to its row), the jog; ASSIGN + |>> / <<|
#   (the bank on a page); REVERB held + pad 4 (DIRECT FX 4 on BUS 1), REVERB (BUS 2), EQ (MFX on, off); PATTERN SELECT,
#   REC, an empty pad, REC (pattern recording), pads A1-A3 during it (they must play samples), REC (rehearsal), STOP;
#   ASSIGN + REC (TR-REC), a step; ASSIGN + MENU (MARK Function Looper), the looper on FOOT (record, play, stop), DEL
#   on the looper's screen (the confirm, F4: cleared); CHROMATIC; TRACK EDIT + ASSIGN + pad 5 (SHIFT + pad 13: UTILITY).
# It prints the audio peak of each phase (the pads during the pattern take must sound) and the CPU.LOG's events.
# A key must be down 60 ms or more: the panel's matrix takes ~32 ms to see it.
# IMG / ELF: another image and its ELF.  SD: a card with the kit loaded (AT=6: 24 s less).  README.md.
set -e
H=$(cd "$(dirname "$0")" && pwd)
P=$H/../..
E=$P/../emu
K=${KEEP:-$PWD/emu_ui}
# AT: the kit loads later at 44.1 kHz (the emulated card is slow; its files twice the size)
if [ "${SR:-44100}" = 22050 ]; then A=${AT:-20}; else A=${AT:-30}; fi
S=${1:-$((26 + A))}
mkdir -p "$K"
rm -f "$K"/ui*.png
make -s -C "$E" out/dp8
rm -rf "$K/sdroot"
# SR=22050: the half-rate build (build22/, out/padloop22.101, its folder /PADLOOP22)
if [ "${SR:-44100}" = 22050 ]; then BD=build22 OIMG=out/padloop22.101 PLDIR=PADLOOP22; else BD=build OIMG=out/padloop.101 PLDIR=PADLOOP; fi
export PLDIR
if [ -n "$SD" ]; then cp "$SD" "$K/sd.img"; else   # SD: a card whose kit is loaded already (a run's sd.img): AT=6
python3 "$H/mkkit.py" "$K/sdroot"
python3 "$E/tools/mkfat.py" "$K/sd.img" "$K/sdroot" > /dev/null
fi
# PAN k: pot 0x0c + k-1, REV k: 0x04 + k-1, fader k: 0x14 + k-1 (kernel panel.c adcmap / panel_pot)
LC_ALL=C awk -v a="$A" -v k="$K" '{ $1 = sprintf("%.2f", $1 + a); gsub("@", k); print }' > "$K/keys.txt" <<'EOK'
0.0 lcd @/ui01_home.png
0.2 press REC1 80
0.5 press HISTORY 80
0.9 lcd @/ui02_soft2.png
1.0 press F1 80
1.4 lcd @/ui03_pitch.png
1.6 pot 0x0e 100
2.0 lcd @/ui04_pitch_pan3.png
2.2 jog 2
2.6 lcd @/ui05_pitch_jog.png
2.8 key ASSIGN down
2.9 press FFWD 80
3.2 lcd @/ui06_bankB.png
3.3 press REW 80
3.5 key ASSIGN up
3.7 press HOME 80
3.9 press HISTORY 80
4.2 key REVERB down
4.3 press REC4 80
4.5 key REVERB up
4.8 lcd @/ui07_direct_fx4.png
5.0 press REVERB 80
5.3 press EQ 80
5.7 lcd @/ui08_mfx_bus2.png
5.9 press EQ 80
6.2 press HOME 80
6.5 press PHANTOM 80
6.9 press REC 80
7.2 press REC2 80
7.6 lcd @/ui09_ptn_standby.png
7.8 press REC 80
9.6 press REC1 80
10.1 press REC2 80
10.6 press REC1 80
11.1 press REC3 80
11.6 lcd @/ui10_ptn_rec.png
11.8 press REC 80
12.2 lcd @/ui11_rehearsal.png
12.4 press STOP 80
12.6 key ASSIGN down
12.7 press REC 80
12.9 key ASSIGN up
13.2 lcd @/ui12_trrec.png
13.4 press REC5 80
13.7 lcd @/ui13_trrec_step.png
13.9 press HOME 80
14.05 press STOP 80
14.25 press PHANTOM 80
14.5 key ASSIGN down
14.6 press MENU 80
14.8 key ASSIGN up
15.1 lcd @/ui14_mark_looper.png
15.4 foot down
15.5 foot up
15.6 press REC1 80
16.1 press REC2 80
17.4 foot down
17.5 foot up
18.0 lcd @/ui15_loop_play.png
18.5 foot down
18.6 foot up
19.0 lcd @/ui16_loop_stop.png
19.2 press TUNER 80
19.6 lcd @/ui17_looper.png
19.8 press HISTORY 80
20.1 press F4 80
20.5 lcd @/ui18_loop_confirm.png
20.7 press F4 80
21.2 lcd @/ui19_loop_cleared.png
21.4 press TUNER 80
21.7 press REC4 80
22.1 lcd @/ui20_pad_after.png
22.4 key ASSIGN down
22.5 press REC4 80
22.7 key ASSIGN up
23.0 press REC3 80
23.4 lcd @/ui21_chromatic.png
23.6 press HOME 80
23.9 key HISTORY down
24.0 key ASSIGN down
24.1 press REC5 80
24.3 key ASSIGN up
24.4 key HISTORY up
24.8 lcd @/ui22_utility.png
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
def pk(t0, t1):
    i0, i1 = int((a + t0) * 44100) * 2, int((a + t1) * 44100) * 2
    return max([abs(v) for v in s[i0:i1]] or [0])
for name, t0, t1 in (('pads A1-A3 while the pattern records', 9.6, 11.6), ('the looper recording A1 A2', 15.6, 17.3),
                     ('the loop playing', 17.7, 18.4), ('loop stopped (FOOT)', 18.9, 19.6),
                     ('pad A4 after the clear', 21.7, 22.3), ('CHROMATIC, the third key', 23.0, 23.6)):
    print('peak %-40s %d' % (name, pk(t0, t1)))
EOP
ls "$K"/ui*.png | sed 's|.*/||' | tr '\n' ' '; echo
python3 "$E/tools/mkfat.py" --get "$K/sd.img" /CPU.LOG "$K/CPU.LOG" > /dev/null 2>&1 && grep " ! \| # " "$K/CPU.LOG" | cut -c1-200 | tail -25 || true
