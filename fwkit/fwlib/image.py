"""Flash image model: section descriptor table, sections, rebuild.

Flash image (plaintext, base 0xFFE00000):
  0x0000  vectors + loader            (left untouched)
  0x3840  descriptor table, 21 x (dst:u32, src:u32 flash addr, size:u32)
          entries 0,1: raw memcpy of stage-2 (dst == src - 0xFFE02000)
          others: LZSS sections (size == 0 -> skipped by the loader)
  0x393C  LZSS data, contiguous, in table src order
  ...     0xFF padding up to a multiple of 0x800, last 4 bytes = sum32
"""
import struct
from . import lzss
from .container import IMAGE_ALIGN

FLASH_BASE = 0xFFE00000
TABLE_OFF = 0x3840
TABLE_ENTRIES = 21
STAGE2_RELOC = 0xFFE02000


class Section:
    def __init__(self, index, dst, src, csize, kind):
        self.index, self.dst, self.src, self.csize, self.kind = index, dst, src, csize, kind
        self.data = None          # decompressed bytes
        self.orig = None          # decompressed bytes as loaded
        self.cdata = None         # compressed bytes as loaded

    @property
    def changed(self):
        return self.data != self.orig

    def __repr__(self):
        return f"<{self.kind} #{self.index} dst={self.dst:#x} csize={self.csize:#x}>"


class Image:
    def __init__(self, image):
        self.image = bytes(image)
        self.entries = [list(struct.unpack_from(">III", image, TABLE_OFF + 12 * i))
                        for i in range(TABLE_ENTRIES)]
        self.sections = []
        for i, (dst, src, size) in enumerate(self.entries):
            if size == 0:
                continue
            off = src - FLASH_BASE
            kind = "memcpy" if dst == src - STAGE2_RELOC else "lzss"
            s = Section(i, dst, src, size, kind)
            s.cdata = self.image[off:off + size]
            if kind == "lzss":
                s.data, end = lzss.decode(self.image, off, size)
                if end != off + size:
                    raise ValueError(f"section {i} does not decode exactly")
            else:
                s.data = s.cdata
            s.orig = s.data
            self.sections.append(s)
        lz = sorted((s for s in self.sections if s.kind == "lzss"), key=lambda s: s.src)
        self.data_start = lz[0].src - FLASH_BASE
        self.data_end = lz[-1].src - FLASH_BASE + lz[-1].csize

    def section(self, dst):
        for s in self.sections:
            if s.dst == dst:
                return s
        raise KeyError(f"no section with dst {dst:#x}")

    def section_at(self, addr):
        for s in self.sections:
            if s.dst <= addr < s.dst + len(s.data):
                return s
        return None

    def rebuild(self):
        """Recompress changed LZSS sections and lay the data out again."""
        lz = sorted((s for s in self.sections if s.kind == "lzss"), key=lambda s: s.src)
        out = bytearray(self.image[:self.data_start])
        new_src = {}
        for s in lz:
            blob = lzss.encode(s.data) if s.changed else s.cdata
            new_src[s.index] = (FLASH_BASE + len(out), len(blob))
            out += blob
        # shift zero-size entries the same way as the section they sat behind
        old_to_new = {s.src: new_src[s.index][0] for s in lz}
        for i, e in enumerate(self.entries):
            dst, src, size = e
            if i in new_src:
                src, size = new_src[i]
            elif size == 0 and src in old_to_new:
                src = old_to_new[src]
            elif size == 0 and src == FLASH_BASE + self.data_end:
                src = FLASH_BASE + len(out)
            struct.pack_into(">III", out, TABLE_OFF + 12 * i, dst, src, size)
        total = -(-(len(out) + 4) // IMAGE_ALIGN) * IMAGE_ALIGN
        out += b"\xff" * (total - 4 - len(out)) + bytes(4)
        if len(out) > 0x100000:
            raise ValueError("image larger than the 1 MB flash")
        return bytes(out)

    def ram_image(self):
        """Combined SDRAM view (addresses < 0x10000000)."""
        ram = bytearray()
        for s in self.sections:
            if s.dst < 0x10000000:
                need = s.dst + len(s.data)
                if need > len(ram):
                    ram.extend(bytes(need - len(ram)))
                ram[s.dst:need] = s.data
        return bytes(ram)
