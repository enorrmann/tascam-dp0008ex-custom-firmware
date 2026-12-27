#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""LOOPER on the emulated unit (../../../emu/out/dp8): the image boots, records from a WAV at the codec's input, plays;
what it wrote on the card and what it played are compared with that WAV, sample by sample.  README.md.

    emu_rec.py [SCENE ...] [--img X.101] [--elf X.elf] [--keep DIR]      (no scene: all of them, at the same time)

  rec    a new song: count-in, T1 stopped in bar 3 (4 bars), T2 of 1 bar right after it, UN/REDO twice
  eight  a song with seven loops of 16 bars (all read from the card) and the eighth track recorded over them
  song   an old song (LPS1) opened: mute, pan, STOP and PLAY, clear, the tempo; its file at the end
  tempo  the tempo moved while two loops play: one goes on as a tape, the other gets its stretched version in the background
  freeze a track's insert turned on while it plays, frozen, freed again
  both   a frozen loop that is stretched too, the tempo moved: one file with both in it
  usb    a take of one bar, USB mode and back (the song read again), PLAY, the power off: what is on the card then
  over   a take over a loop dropped half way (the loop back), then a whole one, then UN/REDO
  frag   a card whose free space is in pieces of 300 KB: two takes of 16 bars back to back, across them
  early  a first hit ahead of bar 1: whole in the loop, from PLAY and from the card
  sample a WAV of another rate into a track while another plays: hits in time, made again, UN/REDO
  fit    a WAV heard in the browser, imported into an empty song, the song taken to its tempo
  busy   a WAV of 7 s imported while another track records and one plays
  defrag a loop in pieces on the card made one run while it plays
  tuner  a voice off the note into a take with VOICE TUNE on, seven loops playing
  wave   a WAV with silence first and too much at its end, through the sample editor: AUTO, heard, its seam, made
  short  a loop that ends early, through the same: silence where it was missing
  reset  the editor's values put back by UN/REDO, the markers held at the sample's ends
  hands  the editor's keys and knobs at any moment while it is heard and another loop plays from the card
  thr    the threshold: the transport starts with the sound
  long   a take of 128 bars, 4.5 MB
  full   a card with 700 KB left: the longest take that fits, then no room
  collapse both channels loud and the same (the codec's collapse on the unit) while a loop plays: only the input goes silent
  codec  the input's codec goes wrong while it runs (dp8's `codec` line): the kernel takes it down, resets it and sets it up again,
         the screen and the keys alive meanwhile
  nocard no card: the metronome, no recording
Exit 0: every check passed."""
import array, math, os, random, re, shutil, struct, subprocess, sys

H = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(H, '../../..'))
EMU = os.path.join(ROOT, 'emu')
SR, PRE, HDR, LAT, SS_ = 44100, 256, 32768, 40, 512
T0 = 6.0                                                  # the unit is up (no DSP on the emulator: it waits 1.7 s for it;
                                                          # LOG=1 takes 0.35 s more to measure the idle loop, and 1.8 s to set
                                                          # the input up a part at a time: app.c source_steps)


def bar_frames(bpm10, beats): return (SR * 600 * beats + bpm10 // 2) // bpm10


def header(frames, lead=256, rate=SR):
    n = frames * 4
    h = b'RIFF' + struct.pack('<I', HDR - 8 + n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, rate, rate * 4, 4, 16)
    h += b'JUNK' + struct.pack('<I', HDR - 52) + b'LEAD' + struct.pack('<I', lead)
    h = h.ljust(HDR - 8, b'\0') + b'data' + struct.pack('<I', n)
    return h


def song_bin(bpm10, beats, rec_bars, takes, next_id=20):
    b = b'LPS1' + struct.pack('>HHBB', bpm10, next_id, beats, rec_bars)
    for t in range(8):
        i, bars, ln = takes.get(t, (0, 0, 0))
        b += struct.pack('>HHI', i, bars, ln) + bytes(8) + bytes([0, 64])
    return b + struct.pack('>H', 0)


def song2_bin(bpm10, beats, rec_bars, takes, next_id=20):  # LPS2.  takes: t: (id, bars, frames, fit, insert type, on, freeze, values)
    b = b'LPS2' + struct.pack('>HHBB', bpm10, next_id, beats, rec_bars)
    for t in range(8):
        i, bars, ln, fit, ty, on, frz, v = takes.get(t, (0, 0, 0, 0, 0, 0, 0, [0] * 6))
        b += struct.pack('>HHIBBHIH', i, bars, ln, beats if i else 0, fit, 0, 0, 0) + bytes(18) + bytes([0, 64, ty, on | frz << 1]) + struct.pack('>6h', *v)
    return b + struct.pack('>H', 0)
def take2(b, t, prev=0): return struct.unpack('>HHIBBHIH', b[10 + 52 * t + 18 * prev:][:18])   # id, bars, len, beats, fit, sid, slen, sfx


def le(b):
    a = array.array('h')
    a.frombytes(b[:len(b) & ~1])
    if sys.byteorder == 'big': a.byteswap()
    return a


def wav16(path):
    d = open(path, 'rb').read()
    return le(d[d.index(b'data') + 8:])


def noise(frames, amp, seed):
    r = random.Random(seed)
    return array.array('h', [r.randrange(-amp, amp + 1) for _ in range(frames * 2)])


class Run:
    def __init__(self, name, a):
        self.name, self.a, self.fails = name, a, 0
        self.d = os.path.join(a['keep'], name)
        os.makedirs(self.d, exist_ok=True)
        self.lines = []

    def p(self, f): return os.path.join(self.d, f)

    def ok(self, c, what):
        self.lines.append(('  ok    ' if c else '  FAIL  ') + what)
        if not c: self.fails += 1

    def start(self, secs, keys, files, inp, size=140, prof=None, frag=None):
        root = self.p('sdroot')
        nocard, files = files is None, dict(files or {})
        if not self.a.get('spy'): files['NOSPY'] = b'1'         # (ui/spy.c: its writes are not what these scenes time)
        if os.path.isdir(root): shutil.rmtree(root)            # (this tool's own, of the run before)
        for f, b in files.items():
            os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
            open(os.path.join(root, f), 'wb').write(b)
        os.makedirs(root, exist_ok=True)
        subprocess.run([sys.executable, EMU + '/tools/mkfat.py', self.p('sd.img'), root, '--size', str(size), '--spc', '4'] + (['--frag', frag] if frag else []), check=True, stdout=subprocess.DEVNULL)
        n = len(inp) * 2
        with open(self.p('in.wav'), 'wb') as f:
            f.write(b'RIFF' + struct.pack('<I', 36 + n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, SR, SR * 4, 4, 16) + b'data' + struct.pack('<I', n) + inp.tobytes())
        pots = ['%.2f pot %d 127' % (2.0 + 0.01 * i, 20 + i) for i in range(8)] + ['2.10 pot 2 127'] + \
               ['%.2f pot %d 0' % (2.2 + 0.01 * i, 4 + i) for i in range(8)]
        ks = pots + [k.replace('@', self.d + '/') for k in keys]
        ks.sort(key=lambda s: float(s.split()[0]))
        open(self.p('keys.txt'), 'w').write('\n'.join(ks) + '\n')
        c = [EMU + '/out/dp8', '-s', str(secs)] + ([] if nocard else ['-d', self.p('sd.img'), '-w']) + ['-i', self.p('keys.txt'), '-W', self.p('out.wav'),
             '-I', self.p('in.wav'), '-L', self.p('lcd.png'), '-k', self.p('klog.txt')]
        if self.a['prof']: c += ['-e', self.a['elf'], '-f', '24', '-p', str(prof or secs - 4)]   # (twice as slow)
        c.append(self.a['img'])
        self.proc = subprocess.Popen(c, stdout=open(self.p('stdout.txt'), 'w'), stderr=open(self.p('err.txt'), 'w'))

    def wait(self):
        self.proc.wait()
        e = open(self.p('err.txt')).read()
        self.ok(not any(w in e.lower() for w in ('exception', 'fault', 'halted')), 'no fault')
        k = open(self.p('klog.txt'), errors='replace').read()
        self.ok('panic' not in k.lower() and 'PANIC' not in e, 'no panic')
        if self.name != 'collapse': self.ok('collapse' not in k, 'no codec collapse taken from the input')
        for l in e.splitlines():
            if 'emulated' in l or 'input' in l or 'under' in l: self.lines.append('        ' + l.strip()[:150])
        for l in open(self.p('stdout.txt')).read().splitlines()[:self.a['prof'] and 28]: self.lines.append('        ' + l[:130])
        self.out = wav16(self.p('out.wav'))
        self.inp = wav16(self.p('in.wav'))
        self.kept = self.filtered()

    def filtered(self):                                    # the input as the engine keeps it (0 dB): no DC, 16 bits
        dc, o = [0, 0], array.array('h', bytes(len(self.inp) * 2))
        for i, x in enumerate(self.inp):
            c = i & 1
            x <<= 8
            dc[c] += ((x << 6) - dc[c]) >> 11
            y = ((((x - (dc[c] >> 6)) << 4) * (1 << 27)) >> 31) + 128 >> 8
            o[i] = max(-32768, min(32767, y))
        return o

    def get(self, path):
        f = self.p('got.bin')
        if os.path.exists(f): os.remove(f)
        subprocess.run([sys.executable, EMU + '/tools/mkfat.py', '--get', self.p('sd.img'), path, f], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return open(f, 'rb').read() if os.path.exists(f) else b''

    def awake(self, a, b):                                 # the UI's task was never held: its line of every second is in the log
        t = [int(m) for m in re.findall(r'^ +(\d+) tot', self.get('/CPU.LOG').decode('latin1'), re.M)]
        t = [x for x in t if a - 1 <= x <= b + 1]
        self.ok(len(t) > 2 and all(q - p <= 2 for p, q in zip(t, t[1:])) and sum(q - p == 2 for p, q in zip(t, t[1:])) <= 1, 'the UI is awake all along (%s)' % t)

    def get_ls(self):
        return subprocess.run([sys.executable, EMU + '/tools/mkfat.py', '--ls', self.p('sd.img')], capture_output=True, text=True).stdout

    def onsets(self, a, b, quiet=1500):                    # where sound starts after `quiet` silent frames (the click)
        r, last = [], a - quiet
        for f in range(a, min(b, len(self.out) // 2)):
            if self.out[2 * f] or self.out[2 * f + 1]:
                if f - last >= quiet: r.append(f)
                last = f
        return r

    def find(self, take, near, span):                      # the input frame its first frames are, about `near`
        key = take[200:264]
        for f in range(near - span, near + span):
            if f >= 0 and all(abs(self.kept[2 * f + 200 + j] - key[j]) <= 2 for j in range(64)): return f
        return -1

    def take(self, path, bars, bar, near, what):
        d = self.get(path)
        n = bars * bar
        self.lead = struct.unpack('<I', d[48:52])[0] if len(d) > HDR else 0
        self.ok(len(d) == HDR + 4 * n and d[:HDR] == header(n, self.lead), '%s: %d bars (%d bytes, header)' % (what, bars, len(d)))
        if len(d) <= HDR: return None, -1
        x = le(d[HDR:])
        f = self.find(x, near, 400)
        self.ok(f >= 0, '%s: found in the input at %d (bar 1 heard at %d%+d)' % (what, f, near, f - near))
        if f >= 0:
            m = n - self.lead                              # (then the seam, and what came in before bar 1)
            bad = sum(1 for j in range(2 * m) if abs(x[j] - self.kept[2 * f + j]) > 1)
            bad += sum(1 for j in range(2 * (m + PRE), 2 * n) if abs(x[j] - self.kept[2 * (f - n) + j]) > 1)
            self.ok(not bad, '%s: every sample as played (%d wrong of %d)' % (what, bad, 2 * (n - PRE)))
        return x, f

    def plays(self, loops, bar1, a, b, what, near=1):      # the output, frames a..b: the loops from bar1 on
        g = 127 * 127 * 2 + 127 * 127 // 32
        bad = worst = 0
        for f in range(a, b):
            for c in (0, 1):
                s = sum((x[2 * ((f - bar1) % (len(x) // 2)) + c] * g) >> 7 for x in loops)
                s = max(-32768, min(32767, (((s * 32767) >> 15) + 128) >> 8))
                e = abs(self.out[2 * f + c] - s)
                worst = max(worst, e)
                bad += e > near
        self.ok(not bad, '%s: the output is the loops (%d of %d samples off, worst %d)' % (what, bad, 2 * (b - a), worst))


def settings(song, click=0, countin=1): return struct.pack('>I', 0x4C505231) + bytes([song, click, 80, countin, 1, 1, 0, 0, 0, 0, 127, 0])   # (no monitor)


def scene_rec(r):
    bar = bar_frames(1870, 4)
    bs = bar / SR
    k = ['%.2f press METRO' % T0, '%.2f pot 12 127' % (T0 + .2), '%.2f lcd @metro.png' % (T0 + .4), '%.2f press HOME' % (T0 + .5),
         '%.2f press REC1' % (T0 + .7), '%.2f press REC' % (T0 + .85), '%.2f lcd @armed.png' % (T0 + 1.0)]
    t = T0 + 1.1
    k += ['%.2f press PLAY' % t, '%.2f lcd @count.png' % (t + .5)]
    b1 = t + .02 + bs
    k += ['%.2f lcd @rec.png' % (b1 + 1.5 * bs), '%.2f press STOP' % (b1 + 2.4 * bs), '%.2f press F3' % (b1 + 2.6 * bs),
          '%.2f press REC2' % (b1 + 2.8 * bs), '%.2f lcd @ending.png' % (b1 + 3.3 * bs), '%.2f press F2' % (b1 + 4.6 * bs)]
    u = b1 + 5.2 * bs                                      # T2 is in and saved, the click off
    v = u + 1.3
    k += ['%.2f press UNREDO' % v, '%.2f press UNREDO' % (v + .8), '%.2f lcd @two.png' % (v + 1.5)]
    r.t = (bar, bs, t, b1, u, v)
    r.start(round(v + 1.6, 1), k, {'LOOPER/LOOPER.BIN': settings(1, 2)}, noise(int(SR * (b1 + 5.5 * bs)), 12000, 7))


def check_rec(r):
    bar, bs, t, b1, u, v = r.t
    on = r.onsets(int(SR * (t - .2)), int(SR * (t + bs + .3)))
    r.ok(len(on) >= 4, 'the count-in is heard (%s)' % on[:5])
    if len(on) < 4: return
    c = on[0] - 1                                          # (the click's first sample is 0)
    on = [f - 1 for f in on]
    beats = [i * bar // 4 for i in range(4)]
    r.ok([f - c for f in on[:4]] == beats, 'its beats on their frames %s' % [f - c for f in on[:4]])
    pk = [max(abs(r.out[2 * j]) for j in range(f, f + 600)) for f in on[:4]]
    r.ok(pk[0] > 1.5 * max(pk[1:]), 'the first beat louder (%s)' % pk)
    a = c + bar                                            # bar 1 of the take, as heard
    x1, f1 = r.take('/LOOPER/SONG01/T1_001.WAV', 4, bar, a + LAT, 'T1')
    x2, f2 = r.take('/LOOPER/SONG01/T2_002.WAV', 1, bar, a + 4 * bar + LAT, 'T2')
    if x1 is None or x2 is None: return
    r.ok(f2 - f1 == 4 * bar, 'T2 starts on the frame T1 ends (%d)' % (f2 - f1 - 4 * bar))
    s = int(SR * (u + .2))
    r.plays([x1, x2], a, s, s + 40000, 'T1 + T2')
    s = int(SR * (v + .35))
    r.plays([x1], a, s, s + 12000, 'UN/REDO: T1 alone')
    s = int(SR * (v + 1.2))
    r.plays([x1, x2], a, s, s + 12000, 'UN/REDO again: both')


def scene_eight(r):
    bar = bar_frames(1200, 4)
    r.loops, files, takes = [], {}, {}
    for t in range(7):
        x = noise(8192, 3000, 100 + t)
        n = 16 * bar
        y = array.array('h', (x * (n // 8192 + 1)))[:2 * n]
        for j in range(0, 2 * n, 997): y[j] = (j // 997 * 13 + t) % 4001 - 2000   # (no two blocks alike)
        r.loops.append(y)
        files['LOOPER/SONG01/T%d_%03d.WAV' % (t + 1, t + 1)] = header(n) + y.tobytes()
        takes[t] = (t + 1, 16, n)
    files['LOOPER/SONG01/SONG.BIN'] = song_bin(1200, 4, 2, takes)
    files['LOOPER/LOOPER.BIN'] = settings(1, 0, 0)
    k = ['%.2f press REC8' % (T0 + 1.5), '%.2f press REC' % (T0 + 1.6), '%.2f press PLAY' % (T0 + 1.9), '%.2f lcd @eight.png' % (T0 + 4.0)]
    r.t = (bar, T0 + 1.9)
    r.start(T0 + 8, k, files, noise(int(SR * (T0 + 7)), 6000, 9), size=170, prof=T0 + 3)


def check_eight(r):
    bar, t = r.t
    on = r.onsets(int(SR * (t - .2)), int(SR * (t + 1)))
    r.ok(len(on) == 1, 'it plays (%s)' % on)
    if not on: return
    a = next(f for f in range(on[0] - 8, on[0] + 1)
             if all(abs(r.out[2 * (f + 300) + c] - ((sum((x[600 + c] * 32762) >> 7 for x in r.loops) * 32767 >> 15) + 128 >> 8)) <= 1 for c in (0, 1)))
    r.plays(r.loops, a, a + 100, a + bar + bar // 2, 'seven from the card while the eighth comes in')
    x, f = r.take('/LOOPER/SONG01/T8_020.WAV', 2, bar, a + LAT, 'T8')
    if x is None: return
    r.plays(r.loops + [x], a, a + 2 * bar + 64, min(len(r.out) // 2 - 600, a + 2 * bar + 60000), 'the eight')


def scene_song(r):
    bar = bar_frames(2000, 3)
    x = noise(2 * bar, 9000, 5)
    r.x = x
    files = {'LOOPER/SONG03/T4_002.WAV': header(2 * bar) + x.tobytes(), 'LOOPER/SONG03/SONG.BIN': song_bin(2000, 3, 0, {3: (2, 2, 2 * bar)}),
             'LOOPER/LOOPER.BIN': settings(3)}
    k = ['%.2f press PLAY' % T0, '%.2f press REC2' % (T0 + .5), '%.2f lcd @select.png' % (T0 + .65), '%.2f press REC' % (T0 + .7), '%.2f press REC' % (T0 + .85), '%.2f press REC4' % (T0 + 1),
         '%.2f press REC4' % (T0 + 1.6), '%.2f press STOP' % (T0 + 2.4), '%.2f press PLAY' % (T0 + 3), '%.2f pot 15 0' % (T0 + 4),
         '%.2f key ASSIGN down' % (T0 + 5), '%.2f press UNREDO' % (T0 + 5.1), '%.2f key ASSIGN up' % (T0 + 5.3), '%.2f press FFWD' % (T0 + 6),
         '%.2f jog 1' % (T0 + 6.2), '%.2f lcd @cleared.png' % (T0 + 6.4), '%.2f press INPUT' % (T0 + 6.5), '%.2f lcd @input.png' % (T0 + 6.7),
         '%.2f press REVERB' % (T0 + 6.8), '%.2f lcd @fx.png' % (T0 + 7.0), '%.2f press HOME' % (T0 + 7.1), '%.2f press F4' % (T0 + 7.3),
         '%.2f lcd @menu.png' % (T0 + 7.5), '%.2f press HOME' % (T0 + 7.6)]
    r.t = (bar,)
    r.start(T0 + 10, k, files, noise(1000, 100, 1), size=140)


def check_song(r):
    bar, = r.t
    on = r.onsets(int(SR * (T0 - .5)), int(SR * (T0 + 1)))
    r.ok(len(on) == 1, 'song 3 plays (%s)' % on)
    if on:
        a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - ((((r.x[600] * 32762) >> 7) * 32767 >> 15) + 128 >> 8)) <= 1), on[0])
        r.plays([r.x], a, a + 100, a + SR * 3 // 4, 'its loop')
        s = int(SR * (T0 + 1.2))
        r.ok(not any(r.out[2 * s:2 * s + 20000]), 'REC 4: muted')
        s = int(SR * (T0 + 1.8))
        r.plays([r.x], a, s, s + 8000, 'REC 4 again: in time')
        s = int(SR * (T0 + 2.6))
        r.ok(not any(r.out[2 * s:2 * s + 20000]), 'STOP: silence')
        on = r.onsets(s, s + SR)
        r.ok(len(on) == 1, 'PLAY: sounds again (%s)' % on)
        if on:
            a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - ((((r.x[600] * 32762) >> 7) * 32767 >> 15) + 128 >> 8)) <= 1), on[0])
            r.plays([r.x], a, a + 100, a + 12000, 'from bar 1')
        s = int(SR * (T0 + 4.4))
        r.ok(any(r.out[2 * s:2 * s + 2000:2]) and not any(r.out[2 * s + 1:2 * s + 2001:2]), 'PAN 4 to the left')
        s = int(SR * (T0 + 5.6))
        r.ok(not any(r.out[2 * s:2 * s + 20000]), 'cleared')
    b = r.get('/LOOPER/SONG03/SONG.BIN')
    r.ok(b[:4] == b'LPS2' and struct.unpack('>H', b[4:6])[0] == 2010 and b[8] == 3 and b[9] == 1, 'the song saved: tempo %d, %d beats, bars %d'
         % (struct.unpack('>H', b[4:6])[0] if len(b) > 9 else 0, b[8] if len(b) > 9 else 0, b[9] if len(b) > 9 else 0))
    r.ok(len(b) >= 428 and take2(b, 3) == (0,) * 8 and take2(b, 3, 1) == (2, 2, 2 * bar, 3, 0, 0, 0, 0) and b[10 + 52 * 3 + 37] == 0, 'track 4: empty, its take kept for UN/REDO, the pan')
    r.ok(len(r.get('/LOOPER/SONG03/T4_002.WAV')) == HDR + 8 * bar, 'its file still there')
    f = [p for p in r.get_ls().split() if '/SONG03/T' in p and 'TAKE' not in p]
    r.ok(len(f) == 1, 'REC 2 (empty) with REC off, REC on and off again: nothing recorded (%s)' % f)


def mixed(v): return max(-32768, min(32767, (((v * 32767) >> 15) + 128) >> 8))
G1 = 127 * 127 * 2 + 127 * 127 // 32


def aligned(r, x, near, gain=1):                     # the frame bar 1 is at, from the loop x alone in the output about `near`
    while max(abs(r.out[2 * (near + j)]) for j in range(480)) < 1500: near += 480   # (silence is anywhere)
    n, w = len(x) // 2, [r.out[2 * (near + j)] for j in range(0, 480, 5)]
    y = [mixed((x[2 * i] * gain * G1) >> 7) for i in range(n)]
    for p in range(n):
        if abs(y[p] - w[0]) <= 2 and all(abs(y[(p + 5 * j) % n] - w[j]) <= 2 for j in range(1, 96)): return near - p
    return None


def scene_tempo(r):                                        # 200 -> 210 while T1 (repitch) and T2 (stretch) play
    bar = bar_frames(2000, 4)
    n = 2 * bar
    r.x = array.array('h', [int(4000 * math.sin(2 * math.pi * (200 + 40 * c) * i / n) + 2500 * math.sin(2 * math.pi * (530 + 10 * c) * i / n)) for i in range(n) for c in (0, 1)])
    r.y = array.array('h', bytes(4 * n))
    q = random.Random(61)
    for a in range(0, n, bar // 4):
        for i in range(8000):
            v = int(q.uniform(-9000, 9000) * 2.718 ** (-i / 1800))
            r.y[2 * (a + i)] = r.y[2 * (a + i) + 1] = v
    files = {'LOOPER/SONG01/T1_002.WAV': header(n) + r.x.tobytes(), 'LOOPER/SONG01/T2_003.WAV': header(n) + r.y.tobytes(), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'LOOPER/SONG01/SONG.BIN': song2_bin(2000, 4, 1, {0: (2, 2, n, 0, 0, 0, 0, [0] * 6), 1: (3, 2, n, 1, 0, 0, 0, [0] * 6)})}
    k = ['%.2f press PLAY' % T0] + ['%.2f press FFWD' % (T0 + 1 + .2 * i) for i in range(10)]
    k += ['%.2f lcd @tape.png' % (T0 + 3), '%.2f lcd @making.png' % (T0 + 3.9), '%.2f press REC1' % (T0 + 9), '%.2f press METRO' % (T0 + 9.5), '%.2f lcd @metro.png' % (T0 + 9.8)]
    r.t = (bar, n)
    r.start(T0 + 11, k, files, noise(1000, 100, 1), size=170)


def check_tempo(r):
    bar, n = r.t
    b2 = bar_frames(2100, 4)
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'version' in l]
    r.ok('version T2: ok' in k and 'version T1' not in k, 'T2 made again in the background, T1 not')
    ls = [p for p in r.get_ls().split() if '/SONG01/S' in p and 'SONG.BIN' not in p]
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(len(b) > 400 and struct.unpack('>H', b[4:6])[0] == 2100, 'the song at 210')
    if len(ls) != 1 or len(b) < 400: return r.ok(0, 'one version on the card (%s)' % ls)
    k2 = take2(b, 1)
    r.ok(k2[:5] == (3, 2, n, 4, 1) and ls[0].endswith('S2_%03d.WAV' % (k2[5] & 0x7fff)) and k2[6:] == (2 * b2, 0), 'and in the song: %s, %s' % (k2, ls))
    r.ok(take2(b, 0)[5] == 0, 'T1 has none')
    d = r.get(ls[0])
    r.ok(len(d) == HDR + 8 * b2 and d[:HDR] == header(2 * b2), 'two bars at 210')
    y = le(d[HDR:])
    a = aligned(r, y, int(SR * (T0 + 9.3)))
    if a is None: return r.ok(0, 'T2 alone is that file, its samples')
    r.plays([y], a, int(SR * (T0 + 9.3)), int(SR * (T0 + 10.5)), 'T2 alone, stretched, at its own pitch')
    worst = 0
    s = int(SR * (T0 + 8))
    for f in range(s, s + 30000):                          # T1: as a tape, on the same bars
        p = (f - a) % (2 * b2) * n / (2 * b2)
        i, u = int(p), p - int(p)
        for c in (0, 1):
            x = r.x[2 * i + c] + (r.x[2 * ((i + 1) % n) + c] - r.x[2 * i + c]) * u
            worst = max(worst, abs(r.out[2 * f + c] - (x + y[2 * ((f - a) % (2 * b2)) + c]) * G1 / 32768))
    r.ok(worst < 24, 'T1 with it, as a tape, on the same bars (off by %.1f at most)' % worst)
    e = [abs(r.out[2 * f] - r.out[2 * f - 2]) for f in range(int(SR * (T0 + 1)), int(SR * (T0 + 2.4)))]
    r.ok(any(r.out[2 * int(SR * (T0 + q / 20))] for q in range(20, 60)), 'it sounds all along (steps to %d)' % max(e))
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')


def scene_freeze(r):                                       # T1 through SYNC DELAY, frozen, freed
    bar = bar_frames(2000, 4)
    n = 2 * bar
    r.x = array.array('h', bytes(4 * n))
    for a in (0, bar // 2, bar, bar + 3 * bar // 4):
        for i in range(9000): r.x[2 * (a + i)] = r.x[2 * (a + i) + 1] = int(9000 * math.sin(i * .06) * 2.718 ** (-i / 1500))
    files = {'LOOPER/SONG01/T1_002.WAV': header(n) + r.x.tobytes(), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'LOOPER/SONG01/SONG.BIN': song2_bin(2000, 4, 1, {0: (2, 2, n, 0, 0, 0, 0, [0] * 6)})}
    ty = mfx_enum()
    k = ['%.2f press PLAY' % T0, '%.2f press EQ' % (T0 + .8), '%.2f lcd @fx.png' % (T0 + 2),
         '%.2f press F4' % (T0 + 7), '%.2f lcd @freezing.png' % (T0 + 7.8), '%.2f lcd @frozen.png' % (T0 + 14.8), '%.2f press F4' % (T0 + 15)]
    k += ['%.2f press F3' % (T0 + 1 + .2 * i) for i in range(ty)]
    r.t = (bar, n)
    r.start(T0 + 22, k, files, noise(1000, 100, 1), size=170)


def mfx_enum():                                            # MFX_SYNCDLY's place in padloop/core/mfx.h's list, the last one's
    t = open(os.path.join(ROOT, 'padloop/core/mfx.h')).read()
    t = re.sub(r'/\*.*?\*/', '', next(e for e in re.findall(r'enum\s*\{(.*?)\}', t, re.S) if 'MFX_SYNCDLY' in e), flags=re.S)
    v = [w.split('=')[0].strip() for w in t.split(',') if w.strip()]
    return v.index('MFX_SYNCDLY')


def check_freeze(r):
    bar, n = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'version' in l or 'insert' in l]
    r.ok(k.count('version T1: ok') == 1, 'made once')
    ls = [p for p in r.get_ls().split() if '/SONG01/S' in p and 'SONG.BIN' not in p]
    if len(ls) != 1: return r.ok(0, 'one version on the card (%s)' % ls)
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    k1 = take2(b, 0)
    r.ok(k1[6] == n and k1[7] and b[10 + 38] and b[10 + 39] == 1, 'the song: its version with the insert, freeze off again (%s, insert %d %d)' % (k1, b[48], b[49]))
    y = le(r.get(ls[0])[HDR:])
    s = int(SR * (T0 + 14.2))
    a = aligned(r, y, s, 2)
    if a is None: return r.ok(0, 'frozen: the output is the file, its samples')
    r.plays([array.array('i', [2 * v for v in y])], a, s, s + 30000, 'frozen')
    def db(p, q, m):
        e = sum((r.out[2 * (p + i)] - r.out[2 * (q + i)]) ** 2 for i in range(0, m, 3))
        w = sum(r.out[2 * (q + i)] ** 2 for i in range(0, m, 3))
        return 10 * math.log10((e + 1e-3) / (w + 1e-3))
    f0 = a - n * ((a - int(SR * (T0 + 6))) // n)            # a turn before freeze, one after, one after it was freed
    f0 -= n if f0 + n > int(SR * (T0 + 7)) else 0
    f2 = a + n * ((int(SR * (T0 + 21.8)) - a) // n - 1)
    dry = 10 * math.log10(sum((r.out[2 * (f0 + i)] - mixed((r.x[2 * i] * G1) >> 7)) ** 2 for i in range(n)) / sum(mixed((r.x[2 * i] * G1) >> 7) ** 2 for i in range(n)))
    r.ok(dry > -20, 'the insert is heard (%.1f dB from the loop alone)' % dry)
    e1, e2 = db(a - n, f0, n), db(f2, f0, n)
    r.ok(e1 < -45, 'frozen sounds as live (%.1f dB)' % e1)
    r.ok(e2 < -45, 'and live again (%.1f dB)' % e2)
    e = max(abs(r.out[2 * f] - r.out[2 * (f - n)]) for f in range(int(SR * (T0 + 7)), int(SR * (T0 + 21.8))))
    r.ok(e < 200, 'nothing heard when it changed (%d at most from the turn before)' % e)
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok('ins01 run01 wet00' in u and 'ins01 run00 wet01' in u, 'its insert off while frozen')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')


def scene_both(r):                                         # T1: stretch, a frozen insert (its values out of range: put right), 200 -> 205, then PLAY
    n = 2 * bar_frames(2000, 4)
    r.x = array.array('h', bytes(4 * n))
    for a in range(0, n, n // 8):
        for i in range(9000): r.x[2 * (a + i)] = r.x[2 * (a + i) + 1] = int(9000 * math.sin(i * .06) * 2.718 ** (-i / 1500))
    files = {'LOOPER/SONG01/T1_002.WAV': header(n) + r.x.tobytes(), 'LOOPER/SONG01/S1_007.WAV': header(n) + r.x.tobytes(), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'LOOPER/SONG01/SONG.BIN': song2_bin(2000, 4, 1, {0: (2, 2, n, 1, mfx_enum(), 1, 1, [999] * 6)})}
    k = ['%.2f press FFWD' % (T0 + 2 + .2 * i) for i in range(5)] + ['%.2f press PLAY' % (T0 + 11)]
    r.t = (n,)
    r.start(T0 + 14, k, files, noise(1000, 100, 1), size=170)


def check_both(r):
    n, = r.t
    b2 = bar_frames(2050, 4)
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'version' in l]
    ls = sorted(p.split('/')[-1] for p in r.get_ls().split() if '/SONG01/' in p)
    k1 = take2(r.get('/LOOPER/SONG01/SONG.BIN'), 0)
    r.ok(k1[:5] == (2, 2, n, 4, 1) and k1[6] == 2 * b2 and k1[7], 'the song: its version at 205 with the insert (%s)' % (k1,))
    r.ok(ls == ['S1_%03d.WAV' % (k1[5] & 0x7fff), 'SONG.BIN', 'T1_002.WAV'], 'no other file: the one no take had, the first version, the halves (%s)' % ls)
    y = le(r.get('/LOOPER/SONG01/' + ls[0])[HDR:])
    s = int(SR * (T0 + 11.6))
    a = aligned(r, y, s, 2) if len(y) == 4 * b2 else None
    if a is None: return r.ok(0, 'the output is the file, its samples')
    r.plays([array.array('i', [2 * v for v in y])], a, s, s + 60000, 'it plays')
    u = r.get('/CPU.LOG').decode('latin1')
    if u: r.ok(' run00 wet01' in u, 'without its insert')            # (a release has no log)


def scene_usb(r):
    bar = bar_frames(2000, 2)
    bs = bar / SR
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(2000, 2, 1, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    t = T0 + .6
    m = t + bs + .5
    k = ['%.2f press REC2' % (T0 - .2), '%.2f press REC' % T0, '%.2f press PLAY' % t, '%.2f press MENU' % m, '%.2f jog 1' % (m + .8), '%.2f lcd @sysmenu.png' % (m + 1.1),
         '%.2f press F4' % (m + 1.2), '%.2f lcd @usbmode.png' % (m + 1.8), '%.2f press F1' % (m + 2.0), '%.2f press HOME' % (m + 3.2),
         '%.2f press PLAY' % (m + 4), '%.2f lcd @back.png' % (m + 4.5), '%.2f press FFWD' % (m + 4.6), '%.2f press REC3' % (m + 4.7),
         '%.2f power down' % (m + 5), '%.2f power up' % (m + 6.8), '%.2f lcd @ask.png' % (m + 6.9), '%.2f press F4' % (m + 7), '%.2f lcd @off.png' % (m + 7.3)]
    r.t = (bar, bs, t, m)
    r.start(round(m + 10, 1), k, files, noise(int(SR * (t + 3 * bs)), 9000, 11))


def check_usb(r):
    bar, bs, t, m = r.t
    x = le(r.get('/LOOPER/SONG01/T2_020.WAV')[HDR:])
    r.ok(len(x) == 2 * bar, 'the take is on the card')
    s = int(SR * (m + 2))
    r.ok(not any(r.out[2 * s:2 * s + 2000]), 'USB mode: silence')
    on = r.onsets(s, len(r.out) // 2)
    r.ok(len(on) >= 1, 'back from USB mode, PLAY: it sounds (%s)' % on[:3])
    if on and len(x):
        a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - ((((x[600] * 32762) >> 7) * 32767 >> 15) + 128 >> 8)) <= 1), on[0])
        r.plays([x], a, a + 100, a + 20000, 'the take from the card')
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(b[:4] == b'LPS2' and take2(b, 1) == (20, 1, bar, 2, 0, 0, 0, 0), 'the song has it')
    e = [l for l in open(r.p('err.txt')).read().splitlines() if l.startswith('latch released')]
    r.ok(len(e) == 1 and 'codec down' in e[0] and int(e[0].split()[-2]) >= 750, 'the power off takes the codec down first (%s)' % e)
    log = r.get('/CPU.LOG').decode('latin1')
    if log:
        L = [l for l in log.splitlines() if ' | ' in l and 'tot' in l]
        s = [int(l.split()[0]) for l in L]                 # (no lines while the system menu is open)
        r.ok(len(s) >= 3 and max(b - a for a, b in zip(s, s[1:])) >= 3, 'CPU.LOG: seconds %s, before and after USB mode' % s)
        r.lines += ['        ' + l[:420] for l in L[-2:]] + ['        ' + l[:200] for l in log.splitlines() if l[7:10] in (' ! ', ' # ') or ' ! ' in l[:12]][:12]


def scene_over(r):
    bar = bar_frames(2400, 4)
    bs = bar / SR
    r.x = noise(2 * bar, 9000, 21)
    files = {'LOOPER/SONG01/T1_002.WAV': header(2 * bar) + r.x.tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (2, 2, 2 * bar)}),
             'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    t = T0 + .1                                            # bar 1 at t; the cycle 2 bars = 2 bs
    k = ['%.2f press PLAY' % t, '%.2f key REC down' % (t + .3), '%.2f press REC1' % (t + .4), '%.2f key REC up' % (t + .6),
         '%.2f press UNREDO' % (t + 2.5 * bs), '%.2f lcd @dropped.png' % (t + 2.5 * bs + .3), '%.2f key REC down' % (t + 4.3 * bs), '%.2f press REC1' % (t + 4.4 * bs),
         '%.2f key REC up' % (t + 4.6 * bs), '%.2f press UNREDO' % (t + 9.4 * bs)]
    r.t = (bar, bs, t)
    r.start(round(t + 11.2 * bs, 1), k, files, noise(int(SR * (t + 9 * bs)), 9000, 13))


def check_over(r):
    bar, bs, t = r.t
    on = r.onsets(int(SR * (t - .2)), int(SR * (t + 1)))
    r.ok(len(on) == 1, 'it plays (%s)' % on)
    if not on: return
    g = lambda f: (((r.x[2 * f] * 32762) >> 7) * 32767 >> 15) + 128 >> 8
    a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - g(300)) <= 1), on[0])
    r.plays([r.x], a, a + 64, a + 2 * bar, 'the loop until the cycle comes round, armed over it')
    s = a + 2 * bar + 600
    r.ok(not any(r.out[2 * s:2 * (s + 4000)]), 'its take: the old loop silent')
    s = a + int(3.1 * bar)
    r.plays([r.x], a, s, a + 4 * bar, 'the take dropped: the old loop back, in time')
    d = r.get('/LOOPER/SONG01/SONG.BIN')
    f = [p for p in r.get_ls().split() if '/SONG01/T' in p and 'TAKE' not in p]   # (none of T2, which REC chose first)
    r.ok(sorted(f) == ['/LOOPER/SONG01/T1_002.WAV', '/LOOPER/SONG01/T1_020.WAV'], 'both takes on the card, no more (%s)' % f)
    r.ok((take2(d, 0)[:3], take2(d, 0, 1)[:3]) == ((2, 2, 2 * bar), (20, 1, bar)), 'UN/REDO: the old one is the song\'s, the new one kept')
    x, f = r.take('/LOOPER/SONG01/T1_020.WAV', 1, bar, a + 6 * bar + LAT, 'the new take')
    if x is None: return
    r.plays([x], a + 6 * bar, a + 7 * bar + 64, a + int(8.8 * bar), 'the new one plays')
    # (its bar 1 is the bar it was asked in: the cycle was the new one's, of one bar)
    r.plays([r.x], a + 9 * bar, a + int(9.7 * bar), min(len(r.out) // 2 - 600, a + 11 * bar), 'UN/REDO: the old one again, in time')


def scene_full(r):
    bar = bar_frames(3000, 2)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(3000, 2, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    files['FILLER.BIN'] = b'x' * ((140 * 2048 - 2048 - 32 - 2 * 560) * SS_ - 700 * 1024)
    k = ['%.2f press REC1' % T0, '%.2f press REC' % (T0 + .2), '%.2f press PLAY' % (T0 + 1.2), '%.2f press REC2' % (T0 + 5.4), '%.2f press REC' % (T0 + 5.5), '%.2f lcd @full.png' % (T0 + 6.0)]
    r.t = (bar,)
    r.start(T0 + 6.5, k, files, noise(int(SR * (T0 + 6)), 9000, 12))


def check_full(r):
    bar, = r.t
    n = (len(r.get('/LOOPER/SONG01/T1_020.WAV')) - HDR) // 4 / bar
    r.ok(n in (4, 8), 'a card with 700 KB left, nobody presses STOP: T1 ends by itself, %g bars' % n)
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(struct.unpack('>HH', b[10:14]) == (20, int(n)), 'and the song has it')
    r.ok(not any(p in r.get_ls() for p in ('T2_', 'TAKE')), 'no room for T2: no file left')


def scene_frag(r):                                         # (the free space: 24 holes of 300 KB between files)
    bar = bar_frames(3000, 2)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(3000, 2, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    for i in range(24): files['A%02dA.HOL' % i], files['A%02dB.BIN' % i] = bytes(300 * 1024), b'x' * 5000
    files['ZFILLER.BIN'] = b'x' * ((140 * 2048 - 2048 - 32 - 2 * 560) * SS_ - 24 * 306 * 1024 - 400 * 1024)
    bs = bar / SR
    k = ['%.2f press REC1' % T0, '%.2f press REC' % (T0 + .2), '%.2f press PLAY' % (T0 + .5), '%.2f press REC2' % (T0 + 2), '%.2f press STOP' % (T0 + .5 + 15.4 * bs),
         '%.2f press STOP' % (T0 + .5 + 31.4 * bs)]
    r.t = (bar, bs)
    r.start(round(T0 + 1.2 + 34 * bs, 1), k, files, noise(int(SR * (T0 + 1 + 34 * bs)), 9000, 15))


def check_frag(r):
    bar, bs = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    d = r.get('/LOOPER/SONG01/T1_020.WAV')
    r.ok(len(d) == HDR + 64 * bar and d[:HDR] == header(16 * bar), 'T1 across the holes: 16 bars, %d bytes' % len(d))
    if len(d) <= HDR: return
    x = le(d[HDR:])
    on = int(SR * (T0 + .5))
    a = r.find(x, on + 1200, 2500)
    r.ok(a >= 0, 'found in the input at %d' % a)
    n = 2 * (16 * bar - PRE)
    r.ok(a >= 0 and not sum(abs(r.kept[2 * a + j] - x[j]) > 1 for j in range(n)), 'every sample as played (%d)' % n)
    o = a - LAT                                            # the output frame bar 1 was heard at, about
    g = 127 * 127 * 2 + 127 * 127 // 32
    y = lambda f: (((x[2 * f] * g) >> 7) * 32767 >> 15) + 128 >> 8
    s = o + int(17.2 * bar)
    p = next((p for p in range(s - 200, s + 200) if all(abs(r.out[2 * (p + j)] - y(int(1.2 * bar) + j)) <= 1 for j in range(40))), None)
    r.ok(p is not None, 'and heard again after it')
    if p is not None: r.plays([x], p - int(1.2 * bar), p, p + 13 * bar, 'its loop from the card, whole')
    e = r.get('/LOOPER/SONG01/T2_021.WAV')
    r.ok(len(e) == HDR + 64 * bar and e[:HDR] == header(16 * bar), 'T2, back to back: 16 bars more (%d bytes)' % len(e))
    if len(e) > HDR and a >= 0:
        z, m = le(e[HDR:]), 2 * (a + 16 * bar)
        n = min(n, len(r.kept) - m)
        r.ok(not sum(abs(r.kept[m + j] - z[j]) > 1 for j in range(n)), 'T2: every sample as played (%d)' % n)
    r.ok('TAKE' not in r.get_ls(), 'no file left over')
    chk = [l for l in k.splitlines() if 'gives no more' in l]
    r.ok(not chk, 'the card had room (%s)' % chk)
    g = [int(l.split(' grow')[1].split('/')[0]) for l in r.get('/CPU.LOG').decode('latin1').splitlines() if ' grow' in l]
    if g: r.ok(max(g) < 150, 'the file grew in steps of %d ms at most' % max(g))


def scene_long(r):                                         # 70 bars and a STOP: 128, 25.6 s, six times a track's memory
    bar = bar_frames(3000, 1)
    bs = bar / SR
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(3000, 1, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    k = ['%.2f press REC1' % T0, '%.2f press REC' % (T0 + .2), '%.2f press PLAY' % (T0 + .5), '%.2f press STOP' % (T0 + .5 + 70.4 * bs), '%.2f lcd @long.png' % (T0 + .5 + 131 * bs)]
    r.t = (bar, bs)
    r.start(round(T0 + .8 + 150 * bs, 1), k, files, noise(int(SR * (T0 + 1 + 129 * bs)), 9000, 16))


def check_long(r):
    bar, bs = r.t
    d = r.get('/LOOPER/SONG01/T1_020.WAV')
    r.ok(len(d) == HDR + 512 * bar and d[:HDR] == header(128 * bar), 'T1: 128 bars, %d bytes' % len(d))
    if len(d) <= HDR: return
    x = le(d[HDR:])
    a = r.find(x, int(SR * (T0 + .5)) + 1200, 2500)
    n = 2 * (128 * bar - PRE)
    r.ok(a >= 0 and not sum(abs(r.kept[2 * a + j] - x[j]) > 1 for j in range(n)), 'every sample as played (%d)' % n)
    g = 127 * 127 * 2 + 127 * 127 // 32
    y = lambda f: (((x[2 * f] * g) >> 7) * 32767 >> 15) + 128 >> 8
    s = a - LAT + int(128.2 * bar)
    p = next((p for p in range(s - 200, s + 200) if all(abs(r.out[2 * (p + j)] - y(int(.2 * bar) + j)) <= 1 for j in range(40))), None)
    r.ok(p is not None, 'and heard again after it')
    if p is not None: r.plays([x], p - int(.2 * bar), p, p + 20 * bar, 'from memory, then from the card')


def scene_thr(r):                                          # stopped, REC on, -30 dB: the sound starts it
    bar = bar_frames(2400, 4)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 1) + bytes([11])}
    n = int(SR * (T0 + 2.5))
    k = ['%.2f press INPUT' % T0, '%.2f lcd @quiet.png' % (T0 + .5), '%.2f press HOME' % (T0 + .6), '%.2f press REC' % (T0 + .8), '%.2f lcd @wait.png' % (T0 + 1.6),
         '%.2f lcd @rec.png' % (T0 + 3.2), '%.2f press INPUT' % (T0 + 3.3), '%.2f lcd @loud.png' % (T0 + 3.7), '%.2f press INPUT' % (T0 + 3.8),
         '%.2f lcd @monitor.png' % (T0 + 4.0), '%.2f press STOP' % (T0 + 4.1)]
    r.t = (bar, n)
    r.start(T0 + 6.5, k, files, noise(n, 60, 17) + noise(int(SR * 3.5), 9000, 18))


def check_thr(r):
    bar, n = r.t
    x, a = r.take('/LOOPER/SONG01/T1_020.WAV', 2, bar, n - 256, 'started by the sound')
    r.ok(n - 262 <= a <= n - 250, 'its bar 1 %d frames before the sound' % (n - a))


def scene_early(r):                                        # the first hit about 60 ms ahead of bar 1: whole, at every start
    bar = bar_frames(2400, 4)
    bs = bar / SR
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 1)}
    t = T0 + .5
    n = int(SR * (t + bs - .02))
    x = noise(n, 6, 19) + noise(int(SR * 3), 12000, 20)
    for j in range(2 * n, len(x)): x[j] = int(x[j] * max(0, 1 - (j - 2 * n) / 30000))
    u = t + 3.2 * bs
    k = ['%.2f press REC1' % T0, '%.2f press REC' % (T0 + .2), '%.2f press PLAY' % t, '%.2f press STOP' % u, '%.2f press PLAY' % (u + .5), '%.2f press STOP' % (u + 1.8),
         '%.2f press UNREDO' % (u + 2.1), '%.2f press UNREDO' % (u + 2.6), '%.2f press PLAY' % (u + 3.3)]
    r.t = (bar, bs, n, u)
    r.start(round(u + 5, 1), k, files, x)


def check_early(r):
    bar, bs, n, u = r.t
    d = r.get('/LOOPER/SONG01/T1_020.WAV')
    x, a = r.take('/LOOPER/SONG01/T1_020.WAV', 1, bar, n + (struct.unpack('<I', d[48:52])[0] if len(d) > HDR else 0) - PRE, 'a hit ahead of bar 1')
    if x is None: return
    e = a - n                                              # the frames of the hit before bar 1
    r.ok(300 < e < 3700 and e + PRE <= r.lead <= e + PRE + 128, 'the hit %.1f ms ahead of bar 1: kept (%d frames, lead %d)' % (e * 1000 / SR, e, r.lead))
    g = 127 * 127 * 2 + 127 * 127 // 32
    y = lambda f: (((x[2 * (f % bar)] * g) >> 7) * 32767 >> 15) + 128 >> 8
    for w, s in ('PLAY', u + .5), ('from the card, PLAY', u + 3.3):
        s = int(SR * s)
        on = next((f for f in range(s, s + 6000) if abs(r.out[2 * f]) > 1000), None)
        b = next((b for b in range(on, on + 3000) if all(abs(r.out[2 * (b + j)] - y(j)) <= 1 for j in range(60))), None) if on else None
        r.ok(b is not None and abs(b - on - e) < 8, '%s: it sounds from the hit\'s start (%s frames before bar 1)' % (w, b and b - on))
        if b: r.plays([x], b - bar, b - e, b + bar + 6000, '%s: whole, and round' % w)   # (STOP comes after)


def wav24(rate, x):                                        # stereo, 24 bits
    d = b''.join(struct.pack('<i', v << 8)[:3] for v in x)
    return b'RIFF' + struct.pack('<I', 36 + len(d)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, rate, rate * 6, 6, 24) + b'data' + struct.pack('<I', len(d)) + d


def scene_sample(r):                                       # a 48 kHz, 24-bit beat into T2 while T1 plays: stretched, then a fifth up, then UN/REDO
    bar = bar_frames(2400, 4)
    r.x = noise(2 * bar, 3000, 22)
    n = 86000                                              # 1.79 s at 48 kHz: 134 BPM a bar... two bars at 240 are 2 s
    y = array.array('h', bytes(4 * n))
    r.at = [0, 10750, 16000, 21500, 32250, 43000, 53750, 59000, 64500, 75250]
    q = random.Random(23)
    for a in r.at:
        for i in range(6000):
            v = int(q.uniform(-12000, 12000) * 2.718 ** (-i / 1500))
            if a + i < n: y[2 * (a + i)] = y[2 * (a + i) + 1] = v
    r.n = n
    files = {'LOOPER/SONG01/T1_002.WAV': header(2 * bar) + r.x.tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (2, 2, 2 * bar)}),
             'LOOPER/LOOPER.BIN': settings(1, 0, 0), 'SAMPLES/BEAT.WAV': wav24(48000, y)}
    t = T0 + .1
    k = ['%.2f press PLAY' % t, '%.2f press REC2' % (t + .3), '%.2f press HISTORY' % (t + .5), '%.2f lcd @none.png' % (t + .8), '%.2f press F1' % (t + .9),
         '%.2f jog 1' % (t + 1.3), '%.2f press F4' % (t + 1.6), '%.2f lcd @browse.png' % (t + 2.1), '%.2f press F4' % (t + 2.2), '%.2f lcd @making.png' % (t + 2.8),
         '%.2f lcd @made.png' % (t + 7.8), '%.2f pot 12 43' % (t + 9.4), '%.2f pot 16 100' % (t + 9.6), '%.2f lcd @edit.png' % (t + 9.9), '%.2f press F4' % (t + 10), '%.2f press UNREDO' % (t + 17)]
    r.t = (bar, t)
    r.start(t + 22, k, files, noise(1000, 100, 1), size=170)


def check_sample(r):
    bar, t = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'import' in l or 'render' in l]
    r.ok(k.count(': ok, 2 bars') == 3 and 'fit 0 pitch 0' in k and 'fit 1 pitch 7' in k, 'imported and made, then made again a fifth up')
    on = r.onsets(int(SR * (t - .2)), int(SR * (t + 1)))
    if not on: return r.ok(0, 'T1 plays')
    g = lambda f: (((r.x[2 * f] * 32762) >> 7) * 32767 >> 15) + 128 >> 8
    a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - g(300)) <= 1), on[0])
    ls = sorted(p for p in r.get_ls().split() if '/SONG01/' in p)
    r.ok(ls == ['/LOOPER/SONG01/' + f for f in ('S2_022.WAV', 'SONG.BIN', 'T1_002.WAV', 'T2_020.WAV', 'T2_021.WAV')], 'the import and its version for the tempo, what was made of it (%s)' % ls)
    d = r.get('/LOOPER/SONG01/T2_021.WAV')
    r.ok(len(d) == HDR + 8 * bar and d[:HDR] == header(2 * bar), 'the last one: 2 bars')
    s = r.get('/LOOPER/SONG01/T2_020.WAV')
    r.ok(len(s) == HDR + 4 * r.n and s[:HDR] == header(r.n, rate=48000), 'the import: its own %d frames at 48 kHz' % r.n)
    if len(d) <= HDR: return
    x = le(d[HDR:])
    e = [sum(abs(x[2 * (i * 64 + j)] - x[2 * (i * 64 + j) - 2]) for j in range(0 if i else 1, 64)) for i in range(2 * bar // 64)]
    hit = [i for i in range(len(e)) if e[i] > 64 * 300 and e[i] > 4 * (sum(e[max(0, i - 6):i]) / 6 if i else 0)]
    hit = [p for i, p in enumerate(hit) if not i or p > hit[i - 1] + 3]   # (its blocks: one hit)
    want = [f * 2 * bar // r.n // 64 for f in r.at]
    r.ok(len(hit) == len(want) and all(abs(p - q) <= 2 for p, q in zip(hit, want)), 'every hit once, on its time (%s, %s)' % (hit, want))
    s = int(SR * (t + 16))
    r.plays([r.x, x], a, s, s + 40000, 'T1 + T2, in time')
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(take2(b, 1)[:3] == (20, 2, r.n), 'UN/REDO: the import again (%s)' % (take2(b, 1),))
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late while it was made')


def scene_busy(r):                                         # T3 recording 8 bars and T1 playing from the card's stream while 7 s of 48 kHz, 24 bits go into T2
    bar = bar_frames(2400, 4)
    r.x = noise(8 * bar, 3000, 50)
    q = random.Random(51)
    b = array.array('h', (q.randrange(-6000, 6000) for _ in range(2 * 48000))) * 7
    files = {'LOOPER/SONG01/T1_002.WAV': header(8 * bar) + r.x.tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 4, {0: (2, 8, 8 * bar)}),
             'LOOPER/LOOPER.BIN': settings(1, 0, 0), 'SAMPLES/LONG.WAV': wav24(48000, b)}
    t = T0
    bs = bar / SR
    k = ['%.2f press PLAY' % t, '%.2f press REC3' % (t + .4), '%.2f press REC' % (t + .6), '%.2f press REC2' % (t + 8 * bs - .8),
         '%.2f press HISTORY' % (t + 1), '%.2f press F1' % (t + 1.3), '%.2f jog 1' % (t + 1.8), '%.2f press F4' % (t + 2.1), '%.2f lcd @pick.png' % (t + 2.7), '%.2f press F4' % (t + 8 * bs + .6), '%.2f lcd @making.png' % (t + 8 * bs + 2)]
    k = [x for x in k if 'REC2' not in x] + ['%.2f press REC2' % (t + 1.15)]
    r.t = (bar, t)
    r.start(round(t + 17 * bs + 10, 1), k, files, noise(int(SR * (t + 17 * bs + 4)), 9000, 52), size=200)


def check_busy(r):
    bar, t = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'import' in l or 'render' in l]
    r.ok('import T2: ok, 8 bars' in k, 'imported and made')
    f = {p[15:17]: p for p in r.get_ls().split() if '/SONG01/T' in p}
    r.ok(sorted(f) == ['T1', 'T2', 'T3'], 'three takes (%s)' % f)
    if 'T3' not in f: return
    d = r.get(f['T3'])
    r.ok(len(d) == HDR + 32 * bar, 'T3: 8 bars')
    x = le(d[HDR:])
    a = r.find(x, int(SR * t) + 8 * bar + 1200, 4000)
    n = 2 * (8 * bar - PRE)
    r.ok(a >= 0 and not sum(abs(r.kept[2 * a + j] - x[j]) > 1 for j in range(n)), 'every sample of it as played')
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')


def scene_fit(r):                                          # an empty song at 120: a WAV heard in the browser, imported, then the song at its tempo
    n = 79012                                              # one bar at 133.9
    r.n = n
    r.x = noise(n, 9000, 31)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(1200, 4, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'SAMPLES/BEAT.WAV': b'RIFF' + struct.pack('<I', 36 + 4 * n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, SR, SR * 4, 4, 16) + b'data' + struct.pack('<I', 4 * n) + r.x.tobytes()}
    t = T0
    k = ['%.2f press HISTORY' % t, '%.2f press F1' % (t + .3), '%.2f jog 1' % (t + .7), '%.2f press F4' % (t + 1), '%.2f press F3' % (t + 1.5), '%.2f lcd @hear.png' % (t + 2.2),
         '%.2f press F4' % (t + 3.2), '%.2f pot 12 127' % (t + 7), '%.2f pot 17 64' % (t + 7.1), '%.2f lcd @set.png' % (t + 7.4), '%.2f press F4' % (t + 7.5), '%.2f press HOME' % (t + 10), '%.2f lcd @home.png' % (t + 10.4), '%.2f press PLAY' % (t + 10.5)]
    r.t = (t,)
    r.start(t + 14.5, k, files, noise(1000, 100, 1), size=170)


def check_fit(r):
    t, = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'import' in l or 'render' in l]
    y = [r.out[2 * i] for i in range(int(SR * (t + 1.9)), int(SR * (t + 2.9)))]
    r.ok(max(map(abs, y)) > 3000, 'heard in the browser (peak %d)' % max(map(abs, y)))
    y = [r.out[2 * i] for i in range(int(SR * (t + 4)), int(SR * (t + 10.3)))]
    r.ok(max(map(abs, y)) < 40, 'and quiet after the pick (peak %d)' % max(map(abs, y)))
    f = [p for p in r.get_ls().split() if '/SONG01/T1_' in p]
    r.ok(len(f) == 2, 'the import and its loop at that tempo (%s)' % f)
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(struct.pack('>H', 1339) in b[:16], 'the song at 133.9')
    bar = bar_frames(1339, 4)
    d = r.get(sorted(f)[-1])
    r.ok(d[:HDR] == header(bar) and len(d) == HDR + 4 * bar, 'its loop: one bar of that, %d frames (the sample has %d)' % (bar, r.n))
    x = le(d[HDR:])
    on = r.onsets(int(SR * (t + 10.4)), int(SR * (t + 11.5)))
    if not on: return r.ok(0, 'it plays')
    g = lambda f: (((x[2 * f] * 32762) >> 7) * 32767 >> 15) + 128 >> 8
    a = next((p for p in range(on[0] - 900, on[0] + 900) if all(abs(r.out[2 * (p + j)] - g(j)) <= 1 for j in range(300, 340))), on[0])
    r.plays([x], a, a + 300, a + 2 * bar, 'played at it')


def soft(n, seed):                                         # noise under ~3 kHz: where it is read is seen to a small part of a frame
    q, a, b, x = random.Random(seed), 0.0, 0.0, array.array('h', bytes(4 * n))
    for i in range(n):
        a += .3 * (q.uniform(-20000, 20000) - a)
        b += .3 * (a - b)
        x[2 * i] = x[2 * i + 1] = int(b)
    return x


def tape(x, n):                                            # the loop x in n frames of the output, linear, one side
    m = len(x) // 2
    o = []
    for f in range(n):
        i, r = divmod(f * m, n)
        o.append(mixed((int(x[2 * i] + (x[2 * ((i + 1) % m)] - x[2 * i]) * r / n) * G1) >> 7))
    return o


def on_tape(r, x, n, near, m, what):                       # the output, m frames from near on, is that
    y = tape(x, n)
    w = [r.out[2 * (near + 5 * j)] for j in range(96)]
    a = next((p for p in range(n) if abs(y[p] - w[0]) <= 12 and all(abs(y[(p + 5 * j) % n] - w[j]) <= 12 for j in range(1, 96))), None)
    if a is None: return r.ok(0, what + ': the output is the loop')
    e = max(abs(r.out[2 * (near + j)] - y[(a + j) % n]) for j in range(m))
    r.ok(e <= 12, '%s: every frame of the output, %d from it at most' % (what, e))


def scene_tape(r):                                         # a 48 kHz WAV of a length of its own into T1: in as it is, played as a tape; then in 4 bars
    n = 200001
    r.x = soft(n, 41)
    r.n = n - 1                                            # (whole bars)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(1200, 4, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'SAMPLES/A.WAV': b'RIFF' + struct.pack('<I', 64 + 4 * n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, 48000, 192000, 4, 16) + b'LIST' + struct.pack('<I', 20) + b'x' * 20 + b'data' + struct.pack('<I', 4 * n) + r.x.tobytes()}
    t = T0
    k = ['%.2f press HISTORY' % t, '%.2f press F1' % (t + .3), '%.2f jog 1' % (t + .7), '%.2f press F4' % (t + 1), '%.2f press F4' % (t + 1.5), '%.2f lcd @made.png' % (t + 3.2),
         '%.2f press PLAY' % (t + 3.5), '%.2f pot 13 26' % (t + 8), '%.2f lcd @bars.png' % (t + 8.2), '%.2f press F4' % (t + 8.4), '%.2f lcd @four.png' % (t + 8.8)]
    r.t = (t,)
    r.start(t + 13.5, k, files, noise(1000, 100, 1), size=170)


def check_tape(r):
    t, = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'import' in l or 'render' in l or 'version' in l]
    if 'import T1' in k: r.ok(k.count('import T1: ok, 2 bars') == 1 and 'render' not in k and 'version' not in k, 'imported, nothing made of it')   # (a release has no log)
    ls = sorted(p for p in r.get_ls().split() if '/SONG01/' in p)
    r.ok(ls == ['/LOOPER/SONG01/SONG.BIN', '/LOOPER/SONG01/T1_020.WAV'], 'one file (%s)' % ls)
    d = r.get('/LOOPER/SONG01/T1_020.WAV')
    x = le(d[HDR:])
    r.ok(d[:HDR] == header(r.n, rate=48000) and len(x) == 2 * r.n and x == r.x[:2 * r.n], 'the samples of the WAV, as they are')
    r.ok(take2(r.get('/LOOPER/SONG01/SONG.BIN'), 0)[:5] == (20, 4, r.n, 4, 0), 'the song: 4 bars of it')
    on_tape(r, x, 2 * 88200, int(SR * (t + 4.5)), 3 * 44100, '2 bars')
    on_tape(r, x, 4 * 88200, int(SR * (t + 9.5)), 3 * 44100, '4 bars')


def beat_wav(first, n, bar):                               # hits on the eighths of bars of `bar` frames from the frame first on, n frames in all
    x = array.array('h', bytes(4 * n))
    q = random.Random(61)
    b = bar / 4
    for k in range(int((n - first) / (b / 2)) + 1):
        amp, dec = (20000, 3000) if k % 2 == 0 else (6000, 700)
        if k % 8 in (2, 6): amp, dec = 14000, 2200
        at = first + round(k * b / 2)
        for i in range(int(dec * 4)):
            if at + i >= n: break
            v = int(amp * math.exp(-i / dec) * (q.uniform(-1, 1) if k % 4 else math.sin(i * .012) * .8 + q.uniform(-.2, .2)))
            for c in (0, 1): x[2 * (at + i) + c] = max(-32768, min(32767, x[2 * (at + i) + c] + v))
    return x, b'RIFF' + struct.pack('<I', 36 + 4 * n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, SR, SR * 4, 4, 16) + b'data' + struct.pack('<I', 4 * n) + x.tobytes()


def scene_short(r):                                        # a loop of 2 bars at 125 that ends 200 ms early: the editor's AUTO, made: silence there
    bar = bar_frames(1250, 4)
    r.n, r.f = 2 * bar, 2 * bar - int(.2 * SR)
    r.x, wav = beat_wav(0, r.f, bar)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(1200, 4, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0), 'SAMPLES/BEAT.WAV': wav}
    t = T0
    k = ['%.2f press HISTORY' % t, '%.2f press F1' % (t + .3), '%.2f jog 1' % (t + .7), '%.2f press F4' % (t + 1), '%.2f press F4' % (t + 1.4), '%.2f press HISTORY' % (t + 3.5), '%.2f press F1' % (t + 4.5),
         '%.2f lcd @auto.png' % (t + 5.8), '%.2f press F4' % (t + 6.2), '%.2f lcd @made.png' % (t + 9)]
    r.start(t + 10, k, files, noise(1000, 100, 1), size=170)


def check_short(r):
    ls = sorted(p for p in r.get_ls().split() if '/SONG01/T1' in p)
    r.lines += ['        ' + l for l in r.get('/CPU.LOG').decode('latin1').splitlines() if 'editor' in l]
    r.ok(len(ls) == 2, 'the import and the loop made of it (%s)' % ls)
    d = r.get(ls[-1])
    r.ok(take2(r.get('/LOOPER/SONG01/SONG.BIN'), 0)[1:3] == (2, r.n) and d[:HDR] == header(r.n), 'its loop: 2 bars, %d frames' % r.n)
    x = le(d[HDR:])
    if len(x) != 2 * r.n: return
    r.ok(x[:2 * (r.f - 300)] == r.x[:2 * (r.f - 300)], 'every sample there was, in its place')
    r.ok(not any(x[2 * (r.f + 300):]), 'silence where it was missing')


def scene_wave(r):                                         # a loop of 2 bars at 125 with 150 ms of nothing first and 600 ms too much: the editor
    bar = bar_frames(1250, 4)
    r.first, r.n = int(.15 * SR), 2 * bar
    r.x, wav = beat_wav(r.first, r.first + r.n + int(.6 * SR), bar)
    files = {'LOOPER/SONG01/SONG.BIN': song_bin(1200, 4, 0, {}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
             'SAMPLES/BEAT.WAV': wav}
    t = T0
    k = ['%.2f press HISTORY' % t, '%.2f press F1' % (t + .3), '%.2f jog 1' % (t + .7), '%.2f press F4' % (t + 1), '%.2f lcd @browse.png' % (t + 1.5), '%.2f press F2' % (t + 1.6),
         '%.2f lcd @open.png' % (t + 3.8), '%.2f press F1' % (t + 4), '%.2f lcd @auto.png' % (t + 5.3), '%.2f press PLAY' % (t + 6), '%.2f lcd @play.png' % (t + 8), '%.2f press STOP' % (t + 11),
         '%.2f press F3' % (t + 11.2), '%.2f press F3' % (t + 11.4), '%.2f lcd @zoom.png' % (t + 11.8), '%.2f press F2' % (t + 12), '%.2f press PLAY' % (t + 12.2), '%.2f lcd @seam.png' % (t + 13.4),
         '%.2f press STOP' % (t + 15.8), '%.2f press F4' % (t + 16), '%.2f lcd @making.png' % (t + 16.2), '%.2f lcd @made.png' % (t + 19), '%.2f press HOME' % (t + 19.2), '%.2f press PLAY' % (t + 19.4), '%.2f lcd @home.png' % (t + 20)]
    r.t = (t,)
    r.start(t + 24, k, files, noise(1000, 100, 1), size=170)


def check_wave(r):
    t, = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'import' in l or 'render' in l or 'sedit' in l]
    ls = sorted(p for p in r.get_ls().split() if '/SONG01/T1' in p)
    r.ok(len(ls) == 2, 'the import and the loop made of it (%s)' % ls)
    d = r.get(ls[-1])
    b = r.get('/LOOPER/SONG01/SONG.BIN')
    r.ok(take2(b, 0)[1:3] == (2, r.n) and d[:HDR] == header(r.n), 'its loop: 2 bars, %d frames (%s)' % (r.n, take2(b, 0)[:3]))
    x = le(d[HDR:])
    if len(x) != 2 * r.n: return
    a = next((a for a in range(r.first - 600, r.first + 600) if x[4000:4200] == r.x[2 * a + 4000:2 * a + 4200]), None)
    r.ok(a is not None and -300 <= a - r.first <= 32, 'from the first hit on (%s frames from it)' % (a is not None and a - r.first))
    if a is None: return
    m = 220                                                # (5 ms of seam)
    r.ok(x[:2 * (r.n - m)] == r.x[2 * a:2 * (a + r.n - m)], 'every sample of the piece, as it was')
    g = lambda i: x[i % len(x)] * .75
    e = lambda p, j: max(abs(r.out[2 * (p + i)] - g(2 * (j + i))) for i in range(0, 400, 3))
    f = int(SR * (t + 7))
    j = next((j for j in range(r.n) if abs(r.out[2 * f] - g(2 * j)) < 40 and e(f, j) < 40), None)
    r.ok(j is not None, 'heard in the editor')
    if j is not None: r.ok(max(abs(r.out[2 * (f + i)] - g(2 * (j + i))) for i in range(3 * SR)) < 40, 'round and round, what is made then, no frame missing')
    y = [abs(r.out[2 * i]) for i in range(int(SR * (t + 11.3)), int(SR * (t + 12)))]
    r.ok(max(y) < 10, 'STOP: quiet')
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')


def scene_hands(r):                                        # the editor's keys and knobs at any moment, heard, while T2 plays from the card and T1 is edited
    bar = bar_frames(2400, 4)
    q = random.Random(int(os.environ.get('SEED', 71)))
    r.x = noise(16 * bar, 3000, 72)
    y = soft(8 * bar + 5000, 73)
    r.n = 8 * bar + 5000
    files = {'LOOPER/SONG01/T1_003.WAV': header(8 * bar) + y[:16 * bar].tobytes(), 'LOOPER/SONG01/T2_002.WAV': header(16 * bar) + r.x.tobytes(),
             'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (3, 8, 8 * bar), 1: (2, 16, 16 * bar)}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    t = T0
    k = ['%.2f press PLAY' % t, '%.2f press REC1' % (t + .1), '%.2f press REC1' % (t + .2), '%.2f press HISTORY' % (t + .4), '%.2f press HISTORY' % (t + .6), '%.2f press PLAY' % (t + .8)]
    f, end = t + 1.2, t + 17
    while f < end:
        w = q.random()
        if w < .45: k.append('%.2f jog %d' % (f, q.choice([-9, -3, -1, 1, 2, 5, 12])))
        elif w < .65: k.append('%.2f pot %d %d' % (f, q.randrange(12, 19), q.randrange(128)))
        elif w < .75: k.append('%.2f key ASSIGN %s' % (f, q.choice(['down', 'up'])))
        else: k.append('%.2f press %s' % (f, q.choice(['REW', 'FFWD', 'F1', 'F2', 'F2', 'F3', 'PLAY', 'PLAY', 'REC3', 'EQ', 'UNREDO'])))
        f += q.uniform(.03, .35)
    k += ['%.2f key ASSIGN up' % end, '%.2f press PLAY' % (end + .1), '%.2f lcd @hands.png' % (end + .4), '%.2f press HISTORY' % (end + .6), '%.2f lcd @page.png' % (end + .9), '%.2f press HOME' % (end + 1), '%.2f lcd @home.png' % (end + 1.5)]
    r.t = (t, end)
    r.start(end + 4, k, files, noise(1000, 100, 1), size=170)


def scene_reset(r):                                        # the editor's values put back, one and all, and the markers held at the sample's ends: five visits
    r.n = n = 8 * bar_frames(2400, 4)
    files = {'LOOPER/SONG01/T1_003.WAV': header(n) + soft(n, 73)[:2 * n].tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (3, 8, n)}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    k, f = ['%.2f press HISTORY' % T0], T0 + .5
    for v in ('9 back > -20 back > 1 back > > 5 back > 3 back @reset.png',         # each value moved and put back
              '5 -10 > -4 9',                                                       # turned on 50 ms past the sample's two ends: held
              '2 -3 wait -3',                                                       # and half a second later: past it
              '30 > -20 > 1 > > 7 > 2 all @all.png',
              'back > -10 > > 9 9 back'):
        k.append('%.2f press HISTORY' % f)
        f += .9
        for x in v.split():
            if x == 'wait': f += .6
            elif x == 'all': k += ['%.2f key ASSIGN down' % f, '%.2f press UNREDO' % (f + .15), '%.2f key ASSIGN up' % (f + .4)]; f += .6
            elif x[0] == '@': k.append('%.2f lcd %s' % (f, x)); f += .1
            elif x in ('>', 'back'): k.append('%.2f press %s' % (f, 'FFWD' if x == '>' else 'UNREDO')); f += .22
            else: k.append('%.2f jog %s' % (f, x)); f += abs(int(x)) * .012 + .08     # (12 ms a detent)
        k.append('%.2f press HISTORY' % (f + .1))
        f += .7
    r.start(f + 6, k, files, noise(1000, 100, 1), size=170)


def check_reset(r):
    e = [l for l in r.get('/CPU.LOG').decode('latin1').splitlines() if 'editor T1' in l]
    r.lines += ['        ' + l[:110] for l in e]
    v = [tuple(int(x) for x in re.search(r'fr (-?\d+)\.\.(-?\d+) (\d+) bars join(\d+) g(-?\d+)', l).groups()) for l in e]
    r.ok(len(v) == 5, 'five visits')
    if len(v) != 5: return
    n, px = r.n, r.n // 128
    r.ok(v[0] == (0, n, 8, 5, 0), 'each value back, one at a time')
    r.ok(v[1] == (0, n, 8, 5, 0), 'the start held at 0, the end at the end')
    r.ok(v[2][0] < -2 * px and v[2][1:] == (n, 8, 5, 0), 'half a second later, past it (%d)' % v[2][0])
    r.ok(v[3] == v[2], 'ASSIGN + UN/REDO: as it was opened')
    r.ok(v[4][0] == 0 and abs(v[4][1] - (n - 10 * px)) < 12 * 24, 'the tempo let go: the end where it was before (%d)' % v[4][1])


def check_hands(r):
    t, end = r.t
    u = r.get('/CPU.LOG').decode('latin1')
    e = [l for l in u.splitlines() if 'editor T1' in l]
    r.lines += ['        ' + l for l in e]
    r.ok(len(e) == 1 and ' dry0' in e[0], 'one visit, its preview never dry')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')
    r.awake(int(t), int(end))
    r.ok(any(r.out[2 * i] for i in range(int(SR * (end + 2)), int(SR * (end + 2.2)))), 'the song goes on')


def scene_tapefrz(r):                                      # such a take in a song, its insert frozen: made at the output's rate and length
    r.x = soft(200000, 42)
    r.start(T0 + 17, ['%.2f press PLAY' % (T0 + 14)], {'LOOPER/SONG01/T1_002.WAV': header(200000, rate=48000) + r.x.tobytes(), 'LOOPER/LOOPER.BIN': settings(1, 0, 0),
            'LOOPER/SONG01/SONG.BIN': song2_bin(1200, 4, 1, {0: (2, 2, 200000, 0, mfx_enum(), 1, 1, [5, 0, 0, 1, 2, 0])})}, noise(1000, 100, 1), size=170)


def check_tapefrz(r):
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'version' in l]
    r.ok(k.count('version T1: ok') == 1, 'made once')
    k1 = take2(r.get('/LOOPER/SONG01/SONG.BIN'), 0)
    d = r.get('/LOOPER/SONG01/S1_%03d.WAV' % (k1[5] & 0x7fff))
    r.ok(k1[2] == 200000 and k1[6] == 2 * 88200 and d[:HDR] == header(2 * 88200) and len(d) == HDR + 8 * 88200, 'its version: 2 bars at 44.1 kHz (%s)' % (k1,))
    y = le(d[HDR:])
    s = int(SR * (T0 + 15))
    a = aligned(r, y, s, 2) if y else None
    if a is None: return r.ok(0, 'the output is the file, its samples')
    r.plays([array.array('i', [2 * v for v in y])], a, s, s + 60000, 'it plays')


def scene_defrag(r):                                       # T1 in runs of 40 KB, playing: DEFRAG makes it one run, no sample of it lost
    bar = bar_frames(2400, 4)
    r.x = noise(4 * bar, 3000, 24)
    files = {'LOOPER/SONG01/T1_002.WAV': header(4 * bar) + r.x.tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (2, 4, 4 * bar)}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)}
    k = ['%.2f press PLAY' % T0, '%.2f press F4' % (T0 + 1), '%.2f jog 3' % (T0 + 1.3), '%.2f lcd @menu.png' % (T0 + 1.6), '%.2f press F4' % (T0 + 1.7), '%.2f lcd @after.png' % (T0 + 2.0)]
    r.t = (bar,)
    r.start(T0 + 9, k, files, noise(1000, 100, 1), size=170, frag='T1_002.WAV:40')


def check_defrag(r):
    bar, = r.t
    k = open(r.p('klog.txt'), errors='replace').read()
    r.lines += ['        ' + l for l in k.splitlines() if 'defrag' in l]
    r.ok('defrag T1: ok' in k, 'done')
    ls = sorted(p for p in r.get_ls().split() if '/SONG01/' in p)
    r.ok(len(ls) == 2 and ls[0].endswith('SONG.BIN') and ls[1] != '/LOOPER/SONG01/T1_002.WAV', 'a new file in the old one\'s place (%s)' % ls)
    d = r.get(ls[1])
    r.ok(d == header(4 * bar) + r.x.tobytes(), 'the same bytes')
    on = r.onsets(int(SR * (T0 - .2)), int(SR * (T0 + 1)))
    if not on: return r.ok(0, 'T1 plays')
    g = lambda f: (((r.x[2 * f] * 32762) >> 7) * 32767 >> 15) + 128 >> 8
    a = next((f for f in range(on[0] - 8, on[0] + 1) if abs(r.out[2 * (f + 300)] - g(300)) <= 1), on[0])
    r.plays([r.x], a, a + 64, int(SR * (T0 + 8.5)), 'T1 all the time')


def scene_tuner(r):                                        # a voice 35 cents over A3 sung into T1 with VOICE TUNE on, seven other loops playing
    bar = bar_frames(2400, 4)
    r.x = [noise(2 * bar, 1200, 40 + t) for t in range(7)]
    files = {'LOOPER/SONG01/T%d_%03d.WAV' % (t + 2, t + 2): header(2 * bar) + x.tobytes() for t, x in enumerate(r.x)}
    files.update({'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 7, {t + 1: (t + 2, 2, 2 * bar) for t in range(7)}), 'LOOPER/LOOPER.BIN': settings(1, 0, 0)})
    import math
    f = 220 * 2 ** (35 / 1200)
    n = int(SR * (T0 + 15))
    one = [sum(math.sin(2 * math.pi * h * i / 4096 + h * h) / (1 + ((h * f - 600) / 300) ** 2) for h in range(1, 11)) for i in range(4096)]
    v = array.array('h', bytes(4 * n))
    for i in range(int(SR * (T0 + 1)), n): v[2 * i] = v[2 * i + 1] = int(6000 * one[int(i * f / SR * 4096) & 4095])
    k = ['%.2f press TUNER' % T0, '%.2f pot 12 127' % (T0 + .3), '%.2f lcd @page.png' % (T0 + 1.9), '%.2f press HOME' % (T0 + 2), '%.2f press REC1' % (T0 + 2.1), '%.2f press REC' % (T0 + 2.2),
         '%.2f press PLAY' % (T0 + 2.5), '%.2f press STOP' % (T0 + 2.5 + 1.5 * bar / SR), '%.2f lcd @home.png' % (T0 + 3.4)]
    r.t = (bar, f)
    r.start(T0 + 14, k, files, v, size=170)


def check_tuner(r):
    bar, f = r.t
    import cmath, math
    ls = [p for p in r.get_ls().split() if '/SONG01/T1_' in p]
    if not ls: return r.ok(0, 'T1 saved')
    x = le(r.get(ls[0])[HDR:])
    def ph(h, o): return cmath.phase(sum(x[2 * (o + i)] * (.5 - .5 * math.cos(2 * math.pi * (i + .5) / 4096)) * cmath.exp(-2j * math.pi * h * 220 * i / SR) for i in range(4096)))
    h, o, z = 2, 20000, []
    for i in range(4):                                     # (its second harmonic's phase, a whole number of periods of 440 Hz apart)
        d = ph(h, o + 1000 * (i + 1)) - ph(h, o + 1000 * i) - 2 * math.pi * h * 220 * 1000 / SR
        z.append(1200 * math.log2(1 + (d + math.pi) % (2 * math.pi) / (2 * math.pi) * SR / 1000 / (h * 220) - .5 * SR / 1000 / (h * 220)))
    r.ok(max(abs(c) for c in z) < 4, 'sung at A3 +35, recorded at A3 %s cents' % ' '.join('%+.1f' % c for c in z))
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(' under0' in u and not any(' under%d' % i in u for i in range(1, 9)), 'no loop late')


def scene_codec(r):                                        # the input's codec goes wrong twice: muted and down (its registers written again cure
    st = bytearray(settings(1, 0, 0)); st[13] = 2              # it), then VCOM off (only down, reset and up does); (the monitor: on)
    r.start(T0 + 13.5, ['%.2f codec 51=30,52=0' % (T0 + 1), '%.2f codec 4a=0' % (T0 + 5.5), '%.2f press INPUT' % (T0 + 12.5)],
            {'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {}), 'LOOPER/LOOPER.BIN': bytes(st)}, noise(int(SR * (T0 + 14)), 6000, 3))


def check_codec(r):
    pk = lambda a, b: max(map(abs, r.out[2 * int(SR * (T0 + a)):2 * int(SR * (T0 + b))]), default=0)
    r.ok(pk(0, .9) > 1000, 'the input is heard (peak %d)' % pk(0, .9))
    r.ok(pk(1.3, 1.9) <= 8, 'the codec muted: silent')
    r.ok(pk(3.3, 3.7) > 1000, 'its registers written again: heard (peak %d)' % pk(3.3, 3.7))
    r.ok(pk(5.8, 6.4) <= 8, 'VCOM off: silent')
    r.ok(pk(12.2, 13.3) > 1000, 'down, reset, up: heard (peak %d)' % pk(12.2, 13.3))
    k = open(r.p('klog.txt'), errors='replace').read()
    r.ok(k.count('zeros in, set again 0') == 2 and k.count('off and on 0') == 1 and k.count('codec: alive') == 2, 'the registers first, the cycle when they do not cure')
    r.awake(T0 + 1, T0 + 13)
    u = r.get('/CPU.LOG').decode('latin1')
    r.ok(u.count('codec probe') == 0 and u.count('input step') == 6, 'nobody asked for a probe; the 6 steps of the start in the log')
    r.lines += ['        ' + l.strip()[:120] for l in u.splitlines() if 'codec probe' in l or 'input step' in l]
    r.lines += ['        ' + l.strip()[:120] for l in k.splitlines() if 'codec' in l]


def scene_collapse(r):                                     # the codec's collapse as on the unit (12-25, 12-26): both channels the same, loud, 1.5 s,
    import math                                            # with a loop playing and the monitor on: the loop goes on, the keys too
    st = bytearray(settings(1, 0, 0)); st[13] = 2
    bar = bar_frames(2400, 4)
    r.x = noise(2 * bar, 3000, 6)
    tb = T0 + 2
    x = noise(int(SR * (tb + 11)), 6000, 5)
    for f in range(int(SR * tb), int(SR * (tb + 1.5))):
        v = max(-32768, min(32767, int(45000 * math.sin(2 * math.pi * 20 * f / SR))))   # (past full scale, as the ADCs were)
        x[2 * f] = x[2 * f + 1] = v
    for f in range(0, int(SR * (T0 + 1.2))): x[2 * f] = x[2 * f + 1] = 0    # (the loop alone, to find it)
    r.t = tb
    r.start(tb + 9, ['%.2f press PLAY' % (T0 + .1), '%.2f press STOP' % (tb + 3.6)],
            {'LOOPER/SONG01/T1_002.WAV': header(2 * bar) + r.x.tobytes(), 'LOOPER/SONG01/SONG.BIN': song_bin(2400, 4, 1, {0: (2, 2, 2 * bar)}), 'LOOPER/LOOPER.BIN': bytes(st)}, x)


def check_collapse(r):
    tb = r.t
    pk = lambda a, b: max(map(abs, r.out[2 * int(SR * (tb + a)):2 * int(SR * (tb + b))]), default=0)
    on = r.onsets(int(SR * (T0 - .1)), int(SR * (T0 + 1)))
    if not on: return r.ok(0, 'T1 plays')
    g = lambda f: (((r.x[2 * f] * 32762) >> 7) * 32767 >> 15) + 128 >> 8
    a = next((f for f in range(on[0] - 400, on[0] + 401) if all(abs(r.out[2 * (f + j)] - g(j)) <= 1 for j in range(600, 640))), on[0])
    r.plays([r.x], a, int(SR * (tb + .4)), int(SR * (tb + 1.9)), 'in the collapse: the loop goes on, without the input', 2)   # (2: what the input's DC filter still lets go)
    r.ok(pk(3.8, 4.8) > 1000, 'the input heard again after (peak %d)' % pk(3.8, 4.8))
    r.awake(tb, tb + 4)
    k = open(r.p('klog.txt'), errors='replace').read()
    r.ok(k.count('codec: collapse, input gated') == 1 and k.count('collapse over, input open') == 1 and 'set again' not in k, 'one collapse, the codec left alone')
    r.lines += ['        ' + l.strip()[:120] for l in k.splitlines() if 'codec' in l]


def scene_nocard(r):                                       # (the kernel looks for the card a while: up 1 s later)
    t = T0 + 1.5
    r.t = t
    r.start(t + 3, ['%.2f press REC1' % t, '%.2f press REC' % (t + .1), '%.2f lcd @nocard.png' % (t + .3), '%.2f press PLAY' % (t + .5), '%.2f press F4' % (t + 2),
                    '%.2f press STOP' % (t + 2.4)], None, noise(1000, 100, 1))


def check_nocard(r):
    on = r.onsets(int(SR * r.t), int(SR * (r.t + 2.9)))
    r.ok(len(on) == 4 and on[1] - on[0] == 22050, 'no card: the metronome plays, STOP stops it (%s)' % on)


SCENES = {'reset': (scene_reset, check_reset), 'short': (scene_short, check_short), 'hands': (scene_hands, check_hands), 'wave': (scene_wave, check_wave), 'tape': (scene_tape, check_tape), 'tapefrz': (scene_tapefrz, check_tapefrz), 'rec': (scene_rec, check_rec), 'eight': (scene_eight, check_eight), 'song': (scene_song, check_song), 'tempo': (scene_tempo, check_tempo), 'freeze': (scene_freeze, check_freeze), 'both': (scene_both, check_both), 'usb': (scene_usb, check_usb),
          'over': (scene_over, check_over), 'full': (scene_full, check_full), 'frag': (scene_frag, check_frag), 'thr': (scene_thr, check_thr), 'early': (scene_early, check_early), 'sample': (scene_sample, check_sample), 'fit': (scene_fit, check_fit), 'busy': (scene_busy, check_busy), 'defrag': (scene_defrag, check_defrag), 'tuner': (scene_tuner, check_tuner), 'long': (scene_long, check_long),
          'codec': (scene_codec, check_codec), 'collapse': (scene_collapse, check_collapse), 'nocard': (scene_nocard, check_nocard)}


def one(name, a):
    r = Run(name, a)
    SCENES[name][0](r)
    r.wait()
    SCENES[name][1](r)
    if not r.fails:                                        # (200 MB a scene, and /tmp may be memory)
        for f in ('sd.img', 'out.wav', 'in.wav'):
            if os.path.exists(r.p(f)): os.remove(r.p(f))
        shutil.rmtree(r.p('sdroot'), ignore_errors=True)
    print('%s: %s\n%s' % (name, 'ok' if not r.fails else 'FAIL', '\n'.join(r.lines)), flush=True)
    return r.fails


def main():
    P = os.path.join(H, '../..')
    a = {'img': os.path.join(P, 'out/looper.101'), 'elf': os.path.join(P, 'build/lp.elf'), 'keep': os.path.join(os.getcwd(), 'emu_out'), 'prof': 0}
    names, v = [], sys.argv[1:]
    while v:
        x = v.pop(0)
        if x == '--prof': a['prof'] = 30
        elif x == '--spy': a['spy'] = 1
        elif x[:2] == '--': a[x[2:]] = os.path.abspath(v.pop(0))
        else: names.append(x)
    names = names or list(SCENES)
    if len(names) == 1: return one(names[0], a) != 0
    subprocess.run(['make', '-s', '-C', EMU, 'out/dp8'], check=True)
    opts = [x for k in ('img', 'elf', 'keep') for x in ('--' + k, a[k])] + (['--prof'] if a['prof'] else []) + (['--spy'] if a.get('spy') else [])
    ps = [subprocess.Popen([sys.executable, os.path.abspath(__file__), n] + opts) for n in names]
    return any([p.wait() for p in ps])


if __name__ == '__main__': sys.exit(main())
