#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""emu/tools/mkfat.py: an SD card image for out/dp8, from a directory.

    mkfat.py OUT.img [DIR] [--size MB] [--spc N] [--frag NAME:KB]   (default 64 MB; DIR's tree goes to the card's root; N sectors a
                                             cluster: a real card has 64, FAT32 then needs 2 GB: 4 or 8 come closer)
                                            (a file NAME.HOL in DIR: its clusters are left free, a hole; it is not on
                                             the card.  So a card whose free space is in pieces.  --frag: the file NAME
                                             in runs of KB with a free cluster between them)
    mkfat.py --ls OUT.img                   (the files on an image, after a run with dp8 -w)
    mkfat.py --get OUT.img /PATH FILE       (a file from the image)

The layout of a card formatted on a PC: an MBR, one FAT32 partition (type 0x0C) at 1 MiB, 512-byte sectors, two
FATs, FSInfo, the backup boot sector, long file names (VFAT) where a name is not 8.3. No mtools / mkfs needed."""
import os, struct, sys, time

SS = 512


def short_ok(name):
    base, _, ext = name.partition('.')
    ok = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-~!#$%&\'()@^`{}')
    return (name == name.upper() and 1 <= len(base) <= 8 and len(ext) <= 3 and name.count('.') <= 1
            and all(c in ok for c in base + ext))


def short_name(name, used):
    if short_ok(name):
        base, _, ext = name.partition('.')
        return base.ljust(8) + ext.ljust(3)
    base, _, ext = name.rpartition('.') if '.' in name else (name, '', '')
    clean = lambda s: ''.join(c for c in s.upper() if c.isalnum() or c in '_-')
    b, e = clean(base)[:6] or 'FILE', clean(ext)[:3]
    for n in range(1, 1000):
        s = (b + '~' + str(n))[:8].ljust(8) + e.ljust(3)
        if s not in used:
            return s
    raise SystemExit('mkfat: too many similar names')


def lfn_entries(name, short):
    csum = 0
    for c in short.encode('ascii'):
        csum = (((csum & 1) << 7) + (csum >> 1) + c) & 0xFF
    u = name.encode('utf-16-le') + b'\0\0'
    u += b'\xff' * ((-len(u)) % 26)
    parts = [u[i:i + 26] for i in range(0, len(u), 26)]
    out = []
    for i, p in enumerate(parts):
        seq = i + 1 | (0x40 if i == len(parts) - 1 else 0)
        out.append(struct.pack('<B10sBBB12sH4s', seq, p[0:10], 0x0F, 0, csum, p[10:22], 0, p[22:26]))
    return out[::-1]


def fat_time(t):
    lt = time.localtime(t)
    return (((lt.tm_hour << 11) | (lt.tm_min << 5) | (lt.tm_sec // 2)),
            (((lt.tm_year - 1980) << 9) | (lt.tm_mon << 5) | lt.tm_mday))


class Fat32:
    def __init__(self, size_mb, spc=1):
        self.total = size_mb * 2048
        self.part = 2048
        self.vol = self.total - self.part
        self.spc = spc
        while self.vol // self.spc > 4 * 1024 * 1024 and self.spc < 64:
            self.spc *= 2
        self.rsv = 32
        n = self.vol // self.spc
        self.fatsz = (n * 4 + SS - 1) // SS + 1
        self.nclus = (self.vol - self.rsv - 2 * self.fatsz) // self.spc
        if self.nclus < 65525:
            raise SystemExit('mkfat: too small for FAT32 (at least 34 MB)')
        self.fat = [0x0FFFFFF8, 0x0FFFFFFF]
        self.data = {}                                  # cluster -> bytes
        self.holes = []
        self.frag = {}                                  # name -> KB a run

    def alloc_frag(self, nbytes, run):              # the clusters of a file in runs of that many
        cb = self.spc * SS
        n = max(1, (nbytes + cb - 1) // cb)
        cl = []
        while len(cl) < n:
            c, k = self.alloc(min(run, n - len(cl)) * cb)
            cl += range(c, c + k)
            h, _ = self.alloc(1)
            self.fat[h] = 0
            self.holes.append(h)
        for a, b in zip(cl, cl[1:] + [0x0FFFFFFF]):
            self.fat[a] = b
        return cl

    def alloc(self, nbytes):
        cb = self.spc * SS
        n = max(1, (nbytes + cb - 1) // cb)
        first = len(self.fat)
        if first + n > self.nclus + 2:
            raise SystemExit('mkfat: the files do not fit')
        for i in range(n):
            self.fat.append(first + i + 1 if i < n - 1 else 0x0FFFFFFF)
        return first, n

    def put(self, first, blob):
        cb = self.spc * SS
        for i in range(0, max(len(blob), 1), cb):
            self.data[first + i // cb] = blob[i:i + cb]

    def add_dir(self, path, cluster, parent):
        used, ents = set(), []
        if parent is not None:
            ents.append(self.dirent('.          ', 0x10, cluster, 0, time.time()))
            ents.append(self.dirent('..         ', 0x10, parent, 0, time.time()))
        items = sorted(os.listdir(path)) if path else []
        subs = []
        for name in items:
            full = os.path.join(path, name)
            st = os.stat(full)
            if name.endswith('.HOL'):
                c, n = self.alloc(st.st_size)
                self.fat[c:c + n] = [0] * n
                self.holes += range(c, c + n)
                continue
            short = short_name(name, used)
            used.add(short)
            if not short_ok(name):
                ents.extend(lfn_entries(name, short))
            if os.path.isdir(full):
                c, _ = self.alloc(SS * self.spc)
                ents.append(self.dirent(short, 0x10, c, 0, st.st_mtime))
                subs.append((full, c))
            else:
                blob = open(full, 'rb').read()
                if name in self.frag:
                    cb = self.spc * SS
                    cl = self.alloc_frag(len(blob), max(1, self.frag[name] * 1024 // cb))
                    for i, c in enumerate(cl):
                        self.data[c] = blob[i * cb:(i + 1) * cb]
                    ents.append(self.dirent(short, 0x20, cl[0], len(blob), st.st_mtime))
                    continue
                c, _ = self.alloc(len(blob)) if blob else (0, 0)
                if blob:
                    self.put(c, blob)
                ents.append(self.dirent(short, 0x20, c, len(blob), st.st_mtime))
        blob = b''.join(ents)
        cb = self.spc * SS
        if len(blob) > cb:                              # a directory larger than its cluster: chain more
            extra, n = self.alloc(len(blob) - cb)
            self.fat[cluster] = extra
        self.put(cluster, blob)
        if len(blob) > cb:
            for i in range(0, len(blob) - cb, cb):
                self.data[extra + i // cb] = blob[cb + i:cb + i + cb]
        for full, c in subs:
            self.add_dir(full, c, cluster if parent is not None else 0)

    @staticmethod
    def dirent(short, attr, cluster, size, mtime):
        t, d = fat_time(mtime)
        return struct.pack('<11sBBBHHHHHHHI', short.encode('ascii'), attr, 0, 0, t, d, d, cluster >> 16, t, d,
                           cluster & 0xFFFF, size)

    def write(self, out):
        f = open(out, 'wb')
        f.truncate(self.total * SS)
        mbr = bytearray(SS)
        mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 0x0C, b'\xfe\xff\xff', self.part, self.vol)
        mbr[510:512] = b'\x55\xaa'
        f.seek(0); f.write(mbr)
        bs = bytearray(SS)
        bs[0:3] = b'\xeb\x58\x90'
        bs[3:11] = b'MSWIN4.1'
        struct.pack_into('<HBHBHHBHHHII', bs, 11, SS, self.spc, self.rsv, 2, 0, 0, 0xF8, 0, 63, 255, self.part, self.vol)
        struct.pack_into('<IHHIHH12sBBBI11s8s', bs, 36, self.fatsz, 0, 0, 2, 1, 6, b'\0' * 12, 0x80, 0, 0x29,
                         0x12345678, b'DP-008EX   ', b'FAT32   ')
        bs[510:512] = b'\x55\xaa'
        fsi = bytearray(SS)
        struct.pack_into('<I', fsi, 0, 0x41615252)
        struct.pack_into('<III', fsi, 484, 0x61417272, self.nclus + 2 - len(self.fat) + len(self.holes),
                         self.holes[0] if self.holes else len(self.fat))
        fsi[510:512] = b'\x55\xaa'
        base = self.part * SS
        for s in (0, 6):
            f.seek(base + s * SS); f.write(bs)
            f.seek(base + (s + 1) * SS); f.write(fsi)
        fat = struct.pack('<%dI' % len(self.fat), *self.fat)
        for k in range(2):
            f.seek(base + (self.rsv + k * self.fatsz) * SS); f.write(fat)
        data0 = base + (self.rsv + 2 * self.fatsz) * SS
        for c, blob in self.data.items():
            f.seek(data0 + (c - 2) * self.spc * SS); f.write(blob)
        f.close()


class Reader:
    def __init__(self, path):
        self.f = open(path, 'rb')
        mbr = self.rd(0, 1)
        self.part = struct.unpack_from('<I', mbr, 454)[0] if mbr[450] in (0x0B, 0x0C) else 0
        bs = self.rd(self.part, 1)
        self.spc, self.rsv, nf = bs[13], struct.unpack_from('<H', bs, 14)[0], bs[16]
        self.fatsz, self.root = struct.unpack_from('<I', bs, 36)[0], struct.unpack_from('<I', bs, 44)[0]
        self.data0 = self.part + self.rsv + nf * self.fatsz

    def rd(self, lba, n):
        self.f.seek(lba * SS)
        return self.f.read(n * SS)

    def chain(self, c):
        out = []
        while 2 <= c < 0x0FFFFFF8:
            out.append(c)
            c = struct.unpack('<I', self.rd(self.part + self.rsv + c * 4 // SS, 1)[c * 4 % SS:c * 4 % SS + 4])[0] & 0x0FFFFFFF
        return out

    def read(self, c, size=None):
        b = b''.join(self.rd(self.data0 + (k - 2) * self.spc, self.spc) for k in self.chain(c))
        return b if size is None else b[:size]

    def entries(self, c):
        b, lfn = self.read(c), []
        for i in range(0, len(b), 32):
            e = b[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = []
                continue
            if e[11] == 0x0F:
                lfn.insert(0, e[1:11] + e[14:26] + e[28:32])
                continue
            short = e[0:8].decode('latin1').rstrip() + ('.' + e[8:11].decode('latin1').rstrip() if e[8:11].strip() else '')
            name = b''.join(lfn).decode('utf-16-le', 'replace').split('\0')[0] if lfn else short
            lfn = []
            if name in ('.', '..') or e[11] & 8:
                continue
            yield name, e[11], struct.unpack_from('<H', e, 20)[0] << 16 | struct.unpack_from('<H', e, 26)[0], \
                struct.unpack_from('<I', e, 28)[0]

    def walk(self, c, pre=''):
        for name, attr, cl, size in self.entries(c):
            yield pre + '/' + name, attr, cl, size
            if attr & 0x10:
                yield from self.walk(cl, pre + '/' + name)


def main(a):
    if not a or a[0] in ('-h', '--help'):
        print(__doc__)
        return 2
    if a[0] == '--ls':
        r = Reader(a[1])
        for p, attr, c, size in r.walk(r.root):
            print('%10s  %s' % ('<dir>' if attr & 0x10 else size, p))
        return 0
    if a[0] == '--get':
        r = Reader(a[1])
        for p, attr, c, size in r.walk(r.root):
            if p.upper() == a[2].upper():
                open(a[3], 'wb').write(r.read(c, size))
                return 0
        print('mkfat: no %s' % a[2])
        return 1
    size, spc, args, frag = 64, 1, [], {}
    i = 0
    while i < len(a):
        if a[i] == '--size':
            size = int(a[i + 1]); i += 2
        elif a[i] == '--spc':
            spc = int(a[i + 1]); i += 2
        elif a[i] == '--frag':
            frag[a[i + 1].split(':')[0]] = int(a[i + 1].split(':')[1]); i += 2
        else:
            args.append(a[i]); i += 1
    fs = Fat32(size, spc)
    fs.frag = frag
    fs.alloc(SS * fs.spc)                               # cluster 2: the root
    fs.add_dir(args[1] if len(args) > 1 else '', 2, None)
    fs.write(args[0])
    print('mkfat: %s: %d MB, FAT32, %d clusters of %d bytes, %d used' % (args[0], size, fs.nclus, fs.spc * SS,
                                                                       len(fs.fat) - 2))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
