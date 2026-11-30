DP008E22_gapless_v8_preview.101
= gapless_repeat v8 + wav_preview v1

gapless v8 (tested on the unit 2026-11-24 with 8 tracks, 8 s loop: no jumps, no hang):
  - stock 3.34 s playback ring (v5c-v7 had cut it to 2.23 s: not enough with 8 tracks)
  - loop cache slot 11 = 2.23 s at bytes 0x680000-0x800000 (record buffer + top SDRAM)
  - srv_loop_start = IN + cache - 0x800: the ring restarts where the cache ends
  - loop return (FUN_00030ed0 -> rr_return): 1 chunk by locate, rest queued
  - read-ahead gate (0x30c54): never more than 2 pending reads (the disk task
    rejects a 3rd and corrupts its count), nothing past OUT with the loop armed
wav_preview: F3 = play/stop the selected WAV in IMPORT TRACK (CD engine, DSP
  step fix at 0x313f6), code in the app extension.

Rebuild (project root, this fwkit):
  fwkit/fw.py build release/src_gapless_v8_preview/gapless_repeat \
                    release/src_gapless_v8_preview/wav_preview -o out/X.101
