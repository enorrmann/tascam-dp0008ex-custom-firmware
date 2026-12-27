#!/usr/bin/env python3
"""Sanity checks on build/kernel.bin: vector table, header, size, and the
LZSS-compressed size (what it will cost in the flash image).

(2.0) And the EMAC: the scheduler switches its registers only between tasks that may use it, so a task created with
RT_NOMAC (the panel) and the handlers that come on any task (no EMAC save of their own) must reach no EMAC instruction
(line A: 0xAxxx).  A static call graph from the ELF (jsr / bsr / jmp to a function); a call through a register is
not followed: listed as a warning.

(2.1) And SRAM code no one reaches: a function in SRAM0 or SRAM1's top whose address is in no word of the image (a
jsr / lea / move of an absolute address, a vector, a table of handlers) and no PC-relative branch's target: a warning,
the SRAM it holds is lost to every other use.  The SRAM code is one section a file (calls inside stay PC-relative, 4 B
against 6: board.h), so --gc-sections cannot drop one function of it: code a port may not use goes in a named section
of its own (audio.c .sram.text.input).  This check finds the next one."""
import os, re, struct, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "fwkit"))

BASE = 0x00600000
elf, binf = sys.argv[1], sys.argv[2]
b = open(binf, "rb").read()
sp, pc = struct.unpack(">II", b[:8])
magic, size, start, _ = struct.unpack(">4sIII", b[0x400:0x410])
err = []
if magic != b"DPK1": err.append(f"bad header magic {magic!r}")
if size != len(b): err.append(f"header size {size} != file {len(b)}")
if pc != start or not BASE <= pc < BASE + len(b): err.append(f"entry {pc:#x} outside image")
if not BASE + len(b) < sp <= 0x800000 or sp & 3: err.append(f"bad initial SP {sp:#x}")
for i in range(2, 256):
    v = struct.unpack_from(">I", b, 4 * i)[0]
    sram = 0xA0000000 <= v < 0xA0008000 or 0xA001D000 <= v < 0xA0020000   # (1.61) SRAM code (copied by _start; rtsram.py)
    if not (BASE <= v < BASE + len(b) or sram) or v & 1:
        err.append(f"vector {i} = {v:#x}")

# (2.0) the EMAC: (root, what it is); a root missing from this link is skipped
EMAC_FREE = [('panel_tick', 'the panel scan (in the tick: no EMAC save)'), ('qspi_isr', 'QSPI interrupt'),
             ('dma_copy_isr', 'DMAC interrupt'), ('dspfx_uart_isr', 'the DSP link interrupt'),
             ('audio_send_isr', 'the send interrupt (k2.1 asm)'), ('audio_dma_in_isr', 'the input DMA interrupt'),
             ('audio_dma_out_isr', 'the output DMA interrupt')]


def emac_check(elf):
    out = subprocess.run(['m68k-linux-gnu-objdump', '-d', elf],
                         capture_output=True, text=True).stdout
    funcs, cur = {}, None
    for line in out.splitlines():
        m = re.match(r'([0-9a-f]{8}) <([^>]+)>:$', line)
        if m:
            cur = funcs.setdefault(m.group(2), {'calls': set(), 'emac': None, 'indirect': False})
            continue
        m = re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{4})[0-9a-f ]*\t(\S+)\s*(.*)', line)
        if not m or cur is None:
            continue
        op, mn, arg = m.group(2), m.group(3), m.group(4)
        if op[0] == 'a' and cur['emac'] is None:
            cur['emac'] = '%s: %s %s' % (m.group(1), mn, arg)
        if mn.startswith(('jsr', 'bsr', 'jmp', 'jbsr')):
            t = re.search(r'<([^>+]+)>', arg)
            if t:
                cur['calls'].add(t.group(1))
            elif '%' in arg:
                cur['indirect'] = True
    errs, warns = [], []
    for root, what in EMAC_FREE:
        if root not in funcs:
            continue
        seen, todo, via = {root}, [root], {root: None}
        while todo:
            f = todo.pop()
            info = funcs.get(f)
            if not info:
                continue
            if info['emac']:
                path, g = [], f
                while g:
                    path.append(g)
                    g = via[g]
                errs.append('%s reaches an EMAC instruction (%s) through %s' %
                            (what, info['emac'], ' <- '.join(path)))
                break
            if info['indirect']:
                warns.append('%s: %s calls through a register (not followed)' % (what, f))
            for c in info['calls']:
                if c not in seen:
                    seen.add(c)
                    via[c] = f
                    todo.append(c)
    return errs, warns


def sram_unreached(elf, image):
    """[(name, size)] of the SRAM functions nothing refers to"""
    syms = subprocess.run(['m68k-linux-gnu-nm', '-S', elf], capture_output=True, text=True).stdout
    fns = {}
    for line in syms.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'Tt':
            a = int(p[0], 16)
            if 0xA0000000 <= a < 0xA0008000 or 0xA001D000 <= a < 0xA0020000:
                fns.setdefault(a, (p[3], int(p[1], 16)))
    words = {struct.unpack_from(">I", image, i)[0] for i in range(0, len(image) - 3, 2)}
    out = subprocess.run(['m68k-linux-gnu-objdump', '-d', elf], capture_output=True, text=True).stdout
    hit, cur, last = set(), None, 'rts'
    for line in out.splitlines():
        m = re.match(r'([0-9a-f]{8}) <([^>]+)>:$', line)
        if m:
            if not last.startswith(('rts', 'rte', 'jmp', 'bra', 'jra', 'trap', 'halt')):
                hit.add(m.group(2))                      # the one before falls into it (rt_none -> rt_idle)
            cur, last = m.group(2), 'rts'
            continue
        m = re.match(r'\s*[0-9a-f]+:\s+[0-9a-f]{4}[0-9a-f ]*\t(\S+)\s*(.*)', line)
        if not m:
            continue
        last = m.group(1)
        for t in re.findall(r'<([^>+]+)>', m.group(2)):  # a branch, a lea / pea d16(pc) or absolute, a move #
            if t != cur:
                hit.add(t)
    return [(n, sz) for a, (n, sz) in sorted(fns.items()) if a not in words and n not in hit]


e_emac, w_emac = emac_check(elf)
w_sram = sram_unreached(elf, b)
err += e_emac
try:
    from fwlib import lzss
    c = len(lzss.encode(b))
    comp = f", LZSS {c} B ({c/1024:.1f} KB)"
except Exception as e:  # fwkit not importable: skip
    comp = f" (LZSS size unknown: {e})"
print(f"kernel.bin: {len(b)} B, entry {pc:#x}, SP {sp:#x}{comp}; EMAC-free roots checked, "
      f"{len(w_emac)} call(s) through a register not followed")
for n, sz in w_sram:
    print(f"WARNING: SRAM code nothing refers to: {n} ({sz} B)")
if err:
    print("\n".join("ERROR: " + e for e in err)); sys.exit(1)
