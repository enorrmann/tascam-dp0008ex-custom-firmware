#!/usr/bin/env python3
"""PADLOOP tools/bench: a test kit for the emulator (or a card): DIR/PADLOOP/P00/A1.WAV .. A8.WAV, made here
(no samples from anywhere else).  A folder with no PROJECT.BIN loads its A1.WAV.. as pads (ui/proj.c): each one is
imported into an S*.WAV of the folder (16-bit at 22.05 kHz) unless it is in that format already.
  A1 kick, A2 snare, A3 hat (mono 44.1 kHz 16-bit), A4 a stereo chord loop (48 kHz 24-bit, 2 s),
  A5 a bass note (mono 22.05 kHz 16-bit), A6 noise sweep (stereo 96 kHz float),
  A7 a 20 s stereo pad already in the engine's format (22.05 kHz 16-bit: played as it is, 1.7 MB: streamed),
  A8 a 14 s stereo arpeggio at 44.1 kHz 16-bit (imported: 1.2 MB at 22.05 kHz: streamed).
In the card's root, for the import menu (emu_import.sh): IMP.WAV, 8 s stereo 48 kHz 24-bit."""
import math, os, random, struct, sys

def wav(path, rate, ch, bits, frames, fn, flt=False):
    align = ch * bits // 8
    out = bytearray()
    for i in range(frames):
        for c in range(ch):
            v = max(-1.0, min(1.0, fn(i / rate, c)))
            if flt: out += struct.pack('<f', v)
            elif bits == 16: out += struct.pack('<h', int(v * 32767))
            else: out += struct.pack('<i', int(v * 8388607))[:3]
    hdr = b'RIFF' + struct.pack('<I', 36 + len(out)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 3 if flt else 1, ch,
          rate, rate * align, align, bits) + b'data' + struct.pack('<I', len(out))
    open(path, 'wb').write(hdr + out)

def main(root):
    d = os.path.join(root, os.environ.get('PLDIR', 'PADLOOP'), 'P00')   # PLDIR=PADLOOP22: the SR=22050 build's
    os.makedirs(d, exist_ok=True)
    rnd = random.Random(7)
    wav(os.path.join(d, 'A1.WAV'), 44100, 1, 16, 9000,
        lambda t, c: 0.9 * math.exp(-t * 14) * math.sin(2 * math.pi * (48 * t + 110 / 40 * (1 - math.exp(-t * 40)))))
    wav(os.path.join(d, 'A2.WAV'), 44100, 1, 16, 8000,
        lambda t, c: math.exp(-t * 25) * (0.5 * rnd.uniform(-1, 1) + 0.4 * math.sin(2 * math.pi * 190 * t)))
    wav(os.path.join(d, 'A3.WAV'), 44100, 1, 16, 2500, lambda t, c: 0.5 * math.exp(-t * 120) * rnd.uniform(-1, 1))
    wav(os.path.join(d, 'A4.WAV'), 48000, 2, 24, 96000,
        lambda t, c: 0.18 * sum(math.sin(2 * math.pi * f * (1.003 if c else 1) * t) for f in (220, 277.2, 329.6, 415.3)))
    wav(os.path.join(d, 'A5.WAV'), 22050, 1, 16, 11025,
        lambda t, c: 0.7 * math.exp(-t * 3) * math.tanh(3 * math.sin(2 * math.pi * 55 * t)))
    wav(os.path.join(d, 'A6.WAV'), 96000, 2, 32, 96000,
        lambda t, c: 0.3 * rnd.uniform(-1, 1) * (t if c else 1 - t), flt=True)
    wav(os.path.join(d, 'A7.WAV'), 22050, 2, 16, 20 * 22050,
        lambda t, c: 0.25 * sum(math.sin(2 * math.pi * f * (1.002 if c else 1) * t + 0.3 * math.sin(0.7 * t))
                                for f in (110, 164.8, 220, 329.6)) * min(1.0, t * 2))
    wav(os.path.join(d, 'A8.WAV'), 44100, 2, 16, 14 * 44100,
        lambda t, c: 0.5 * math.exp(-(t % 0.125) * 20) * math.sin(2 * math.pi * (220, 277.2, 329.6, 440)[int(t * 8) % 4]
                                                                   * (1.003 if c else 1) * t))
    wav(os.path.join(root, 'IMP.WAV'), 48000, 2, 24, 8 * 48000,
        lambda t, c: 0.4 * math.sin(2 * math.pi * (330 if c else 220) * t) * (0.6 + 0.4 * math.sin(2 * math.pi * 2 * t)))

if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'sdroot')
