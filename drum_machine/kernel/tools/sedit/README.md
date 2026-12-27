# sedit: the sample editor's core, checked

`dsplib/sedit.c` finds a loop in a sample (AUTO) and makes it (`se_read`). `src/seditui.c` is its screen; LOOPER's
emulator scenes `wave`, `short` and `hands` (`looper/tools/bench`) walk through it.

| what | |
|---|---|
| `./check.sh` | 20 s. `test_sedit.c` on the PC (ASan, UBSan) and on the emulated chip, with the EMAC: the two lines must be the same and end in `every check ok`. The loop's samples, its seam and silence, the outline's peaks, tempos there and back, tempos in names, AUTO on made-up beats with silence first, too much or too little at the end |
| `auto.c` | AUTO on WAV files: `gcc -O2 -I../../dsplib -I. -o auto auto.c ../../dsplib/sedit.c ../../dsplib/rsdot.c ../../dsplib/rstab.c`, `./auto FILE.wav ...`. `-b BPM` the song's tempo, `-n` the name's is not looked at, `-l` / `-t` / `-c MS` silence first, more after, cut |
| `score.py ./auto FOLDER [LIMIT] [-n] [-v]` | how often AUTO is right on a folder of real loops with their tempo in the name, as they are and made worse |

Figures of 2026-12-27, the loop exact:

| | as they are | silence first | too much | both | cut |
|---|---|---|---|---|---|
| 52 of the MPC's, mostly drums | 90 % | 84 % | 84 % | 82 % | 90 % |
| 240 mixed (drums, basses, voices, pads) | 95 % | 64 % | 65 % | 60 % | 63 % |
| the 52, the name not looked at | 88 % | 78 % | 67 % | 75 % | 75 % |
| the 240, the name not looked at | 95 % | 55 % | 50 % | 46 % | 46 % |

What it misses has no clear beat, or is a 3/2 or 4/3 of its tempo: there the tempo is set by hand. A file that is 1, 2, 4 ..
bars of a whole tempo to the frame is taken as it is: 2 bars at 120 and exactly 1 s more are 2 bars at 96 for it.
