"""Minimal ELF32 big-endian reader (sections + symbols), no dependencies."""
import struct

SHT_SYMTAB, SHT_NOBITS, SHT_REL, SHT_RELA = 2, 8, 9, 4
SHF_ALLOC = 2
SHN_UNDEF = 0


class Sec:
    __slots__ = ("name", "type", "flags", "addr", "offset", "size", "align", "link", "data")


class Elf:
    def __init__(self, path):
        self.path = path
        d = self.raw = open(path, "rb").read()
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 2:
            raise ValueError(f"{path}: not an ELF32 big-endian file")
        (shoff,) = struct.unpack_from(">I", d, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from(">HHH", d, 0x2E)
        self.sections = []
        for i in range(shnum):
            f = struct.unpack_from(">IIIIIIIIII", d, shoff + i * shentsize)
            s = Sec()
            s.name, s.type, s.flags, s.addr, s.offset, s.size, s.link, _, s.align, _ = f
            s.data = b"" if s.type == SHT_NOBITS else d[s.offset:s.offset + s.size]
            self.sections.append(s)
        strtab = self.sections[shstrndx].data
        for s in self.sections:
            s.name = strtab[s.name:strtab.index(b"\0", s.name)].decode()

    def alloc_sections(self):
        return [s for s in self.sections if s.flags & SHF_ALLOC and s.size]

    def symbols(self):
        """Yield (name, value, size, shndx) for every symbol."""
        for st in self.sections:
            if st.type != SHT_SYMTAB:
                continue
            names = self.sections[st.link].data
            for off in range(16, st.size, 16):
                n, value, size, info, other, shndx = struct.unpack_from(">IIIBBH", st.data, off)
                name = names[n:names.index(b"\0", n)].decode()
                if name:
                    yield name, value, size, shndx

    def undefined(self, weak=False):
        """Undefined symbols; weak=False skips weak references (they may stay
        undefined: the linker resolves them to 0)."""
        out = set()
        for st in self.sections:
            if st.type != SHT_SYMTAB:
                continue
            names = self.sections[st.link].data
            for off in range(16, st.size, 16):
                n, value, size, info, other, shndx = struct.unpack_from(">IIIBBH", st.data, off)
                name = names[n:names.index(b"\0", n)].decode()
                if name and shndx == SHN_UNDEF and (weak or info >> 4 != 2):   # STB_WEAK = 2
                    out.add(name)
        return sorted(out)
