DP008E22_gapless_v6_preview_v1.101  (sha256 64f1f9c483c93d76f72a3e9bac2c988b69a0be0792197a4f81c409b2bdf9d256)
= gapless_repeat v6 + wav_preview (F3 play/stop preview in IMPORT TRACK; code in the
  app extension; DSP step fix for CD mode 0x600 at 0x313f6; samples as stored in the WAV).

Tested on the unit 2026-11-24: preview sounds right, import works.
KNOWN ISSUE (under investigation): native loop (Repeat Int 0, 4 s loop) jumps near 1 s.
v6 alone did not show it in earlier tests; being re-checked with the same loop.

Rebuild (from the project root, with this exact fwkit):
  fwkit/fw.py build release/src_gapless_v6_preview_v1/gapless_repeat \
                    release/src_gapless_v6_preview_v1/wav_preview -o out/X.101
