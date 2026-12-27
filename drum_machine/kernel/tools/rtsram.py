#!/usr/bin/env python3
"""The kernel's scheduler into the SRAM the port leaves free (kernel 1.61, rtos/ since 2.0; PORTING.md rule 19).

  rtsram.py OBJCOPY -- LD ARGS...

ARGS is the port's own link (it must hold -o OUT and the kernel objects .../k/<path>.o or .../kernel/<path>.o).  The script links it once
as it is, reads from that link how much of each SRAM area the port leaves free, and moves the scheduler's hot data
and code there, in the order below, each to the first area it fits: the vector table's copy with the scheduler's
variables in its holes (start.S vbr_sram, 2.1: in SRAM0 it is the VBR's table too, elsewhere data only), the periodic
task's control block, the kernel stack (the tick's with the panel's scan, the idle loop's, the level-6 handlers'), the
code of a tick (the panel's scan in it), a switch and a wake-up, then the rest.  What does not fit stays in the SDRAM,
as before 1.61: the port's own SRAM always comes first, and a port that grows takes the room back at its next build.

The move is a section rename (objcopy, as SLOOP's hot code): code to .sram.text.rt.* (SRAM0) or .sram1.text.rt.*
(SRAM1's top), both loaded and copied by _start; .bss data to .rtz.<area>.* in SRAM1's NOLOAD areas, which _start
clears (kernel.ld _rtz_*), or into the loaded areas, where the link writes its zeros.  The final link is the port's
own, with the renamed copies of the objects; when it fails on an area (an ASSERT), the last item of that area goes
back to the SDRAM and the link runs again.

OUT.rtsram.txt lists what went where and what stayed.

An LTO link (padloop LTO=1, k2.1) gives one object for the C, .../lto.o: every C item is looked for there, by the
same section names (-ffunction-sections, -fdata-sections; one partition keeps the static functions' names).
"""
import os
import re
import subprocess
import sys

CROSS = 'm68k-linux-gnu-'

# (area, output section, lowest address, top, loaded, end aligned to 16)
AREAS = [
    ('sram',    '.sram',    0xA0000000, 0xA0008000, True,  False),
    ('sram1x',  '.sram1x',  0xA001D000, 0xA0020000, True,  False),
    ('sram1hi', '.sram1hi', 0xA0018000, 0xA001D000, False, True),
    ('sram1',   '.sram1',   0xA0010000, 0xA0017000, False, True),
    ('sram1m',  '.sram1m',  0xA0017000, 0xA0017FF0, False, False),
]
CODE_AREAS = ['sram', 'sram1x']
DATA_AREAS = ['sram1hi', 'sram1', 'sram1m', 'sram', 'sram1x']   # the NOLOAD areas first: the loaded ones for code
# the link's ASSERT messages (kernel.ld, jt4000 tools/mkld.py) -> the area
ASSERTS = [('SRAM0', 'sram'), ('SRAM1 top', 'sram1x'), ('SRAM1 DMA area', 'sram1'),
           ('SRAM1 middle', 'sram1m'), ('SRAM1 high', 'sram1hi')]

R = 'rtos/rt.o'
RA = 'rtos/rt_cf.o'
AU = 'src/audio.o'
PN = 'src/panel.o'
SY = 'src/sys.o'
S = 'src/start.o'
QS = 'src/qspi.o'
CP = 'src/cpu.o'


def code(obj, *names):
    return [(obj, r'\.text\.%s(\.(constprop|isra|part)\.\d+)*' % re.escape(n), 'code') for n in names]


def data(obj, *names):
    return [(obj, r'\.bss\.(a16\.)?%s(\.\d+)?' % re.escape(n), 'data') for n in names]


# the order: what every tick and every switch reads first (OPTIMIZATIONS.md, kernel 2.0, 2.1)
ITEMS = (
    # 1. what every tick and every switch reads and writes: the scheduler's state and the bit -> task table (in the
    #    vector table's holes: SRAM0's start, where it is the VBR's table too, or anywhere as data), the periodic
    #    task's control block (it holds its context), the jog's state, the kernel's stack (every interrupt's)
    [(S, r'\.bss\.vbr_sram', 'vbr')] +
    data(AU, 'audio_tcb') + data(PN, 'panel_jog_st', 'panel_jog_cnt', 'panel_on') + data(R, 'rt_kstack') +
    # 1b. (k2.1) what every audio fill reads (14 loads a call off the SDRAM before: EMU_SDRAM at rest)
    data(AU, 'render', 'render_ctx', 'post', 'post_ctx', 'running', 'frames_total', 'calib', 'ret_gain', 'send_mux',
         'send_park', 's_zmux', 'hb_on', 'hb_z', 'r_idx', 'r_on', 'hw', 'in_fn', 'wd_irqs', 'wd_t0') +
    # 2. the code of a tick (the jog, the wake-ups), of a switch and the delays (rt_cf.S), the panel's scan
    code(RA, 'rt_core', 'rt_switch') +
    code(PN, 'panel_tick', 'post', 'post_jog', 'led_out', 'led_compose', 'scan_row', 'scan_adc', 'slow_update',
         'do_repeat') + code(QS, 'qspi_led', 'start_next', 'qspi_run') + code(CP, 'gpio1_out_modify') +
    # 3. the app's and the pool's control blocks, the rest of the assembly half
    data(SY, 'app_tcb') + data(R, 'rt_tpool') + code(RA, 'rt_api', 'rt_notify') +
    # 4. the rest: the C half's waits and hand-overs, the panel's state, the rest of the scheduler's
    code(R, 'rt_pick', 'rt_sem_take_slow', 'rt_sem_give_slow', 'rt_wait_on', 'rt_sem_give_isr', 'rt_notify_give_isr',
         'rt_resume', 'rt_suspend') +
    data(PN, 'ev_w', 'ev_r', 'ev_new', 'evs', 'evbuf', 'keys_prev', 'keys_stable', 'row', 'row_t', 'dwell',
         't', 'adc_state', 'adc_late', 'rep_code', 'rep_t', 'pwr', 'foot', 'scans', 'jog_posted', 'led_mask',
         'led_named', 'led_on', 'led_slow', 'led_fast', 'fader_raw', 'fader_f', 'fader7', 'adc_rounds',
         'panel_fader_gen') +
    data(R, 'rt_used', 'rt_tpool_n')
)


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


def sections_of_elf(elf):
    """name -> (addr, size) of the allocated sections"""
    out = run([CROSS + 'readelf', '-SW', elf]).stdout
    secs = {}
    for line in out.splitlines():
        m = re.match(r'\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-f]{8})\s+[0-9a-f]+\s+([0-9a-f]+)\s+\S+\s+(\S*)', line)
        if m and 'A' in m.group(4):
            secs[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16))
    return secs


def area_room(secs):
    room = {}
    for name, sec, lo, hi, _loaded, a16 in AREAS:
        addr, size = secs.get(sec, (lo, 0))
        end = addr + size
        limit = hi
        for other, (a, s) in secs.items():          # another section above it inside the area (jt4000's overlays)
            if other != sec and s and addr < a < limit:
                limit = a
        room[name] = (limit - end, a16)
    return room


def obj_sections(obj):
    """[(name, size, align)] of an object"""
    out = run([CROSS + 'objdump', '-h', obj]).stdout
    res = []
    for line in out.splitlines():
        m = re.match(r'\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+[0-9a-f]+\s+2\*\*(\d+)', line)
        if m:
            res.append((m.group(1), int(m.group(2), 16), 1 << int(m.group(3))))
    return res


def linked_in_sdram(elf):
    """the symbols the first link kept, in the SDRAM"""
    out = run([CROSS + 'nm', elf]).stdout
    keep = set()
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and int(p[0], 16) < 0xA0000000:
            keep.add(p[2])
    return keep


def new_name(area, sec):
    if sec == '.bss.vbr_sram' and area == 'sram':
        return '.sram.vbr'                            # kernel.ld: first in .sram, at 0xA0000000 (the VBR's table)
    tail = re.sub(r'^\.(text|bss|data)\.', '', sec)
    if sec.startswith('.text.'):
        return ('.sram.text.rt.' if area == 'sram' else '.sram1.text.rt.') + tail
    if area == 'sram':
        return '.sram.data.rt.' + tail
    if area == 'sram1x':
        return '.sram1.data.rt.' + tail
    return '.rtz.%s.%s' % (area, tail)


def cost(area_a16, size, align, area):
    loaded = area in ('sram', 'sram1x')                  # SUBALIGN(4)
    return ((size + 3) & ~3) + (0 if loaded else max(0, align - 4))


def main():
    if len(sys.argv) < 4 or sys.argv[2] != '--':
        sys.exit(__doc__)
    objcopy, ld = sys.argv[1], sys.argv[3:]
    out = ld[ld.index('-o') + 1]
    tmp = out + '.rt0'
    first = list(ld)
    first[first.index('-o') + 1] = tmp
    if '-Map' in first:
        i = first.index('-Map')
        del first[i:i + 2]
    r = run(first)
    if r.returncode:
        sys.stderr.write(r.stderr)
        sys.exit(r.returncode)

    room = area_room(sections_of_elf(tmp))
    kept = linked_in_sdram(tmp)
    objs = {}
    for a in ld:
        m = re.search(r'/(?:k|kernel)/((?:src|rtos|third_party)/.+\.o)$', a)   # the ports' $(B)/k/..., drum_machine's $(B)/kernel/...
        if m:
            objs[m.group(1)] = a
    lto = next((a for a in ld if a.endswith('/lto.o') or a == 'lto.o'), None)
    if lto:                                           # (k2.1) the C as one object: the C items are all in it
        for rel, _pat, _kind in ITEMS:
            if rel.endswith('.o') and rel not in objs and not rel.startswith('rtos/rt_cf') and rel != S:
                objs[rel] = lto

    # the items, in order, each to the first area with room
    used = {name: 0 for name, *_ in AREAS}
    placed, left, seen = [], [], set()
    for rel, pat, kind in ITEMS:
        if rel not in objs:
            continue
        for sec, size, align in obj_sections(objs[rel]):
            if (objs[rel], sec) in seen or not re.fullmatch(pat, sec) or not size:
                continue
            sym = re.sub(r'^\.(text|bss|data)\.(a16\.)?', '', sec)
            if sym not in kept:                       # dropped by --gc-sections, or not in the SDRAM
                continue
            seen.add((objs[rel], sec))
            for area in {'code': CODE_AREAS, 'data': DATA_AREAS, 'idata': ['sram', 'sram1x'],
                         'vbr': ['sram'] + DATA_AREAS}[kind]:
                free, a16 = room[area]
                c = cost(a16, size, align, area)
                need = used[area] + c + 3
                if a16:
                    need = (need + 15) & ~15
                if need <= free:
                    used[area] += c
                    placed.append((rel, sec, area, c, sym))
                    break
            else:
                left.append((rel, sec, size, sym))

    # the final link; an area that overflows gives back its last item
    dropped = []
    while True:
        args = list(ld)
        rdir = os.path.join(os.path.dirname(out) or '.', 'rtsram')
        os.makedirs(rdir, exist_ok=True)
        per = {}                                      # by object file (LTO: several items' rel, one file)
        for rel, sec, area, c, sym in placed:
            per.setdefault(objs[rel], []).append((sec, new_name(area, sec)))
        for path, ren in per.items():
            dst = os.path.join(rdir, os.path.relpath(path, os.path.dirname(out) or '.').replace('/', '_'))
            cmd = [objcopy]
            for a, b in ren:
                cmd += ['--rename-section', '%s=%s' % (a, b)]
            r = run(cmd + [path, dst])
            if r.returncode:
                sys.stderr.write(r.stderr)
                sys.exit(1)
            args[args.index(path)] = dst
        r = run(args)
        if not r.returncode:
            break
        area = next((a for k, a in ASSERTS if k in r.stderr), None)
        cand = [i for i, p in enumerate(placed) if area is None or p[2] == area]
        if not cand:
            sys.stderr.write(r.stderr)
            sys.exit(r.returncode)
        rel, sec, area, c, sym = placed.pop(cand[-1])
        dropped.append(sym)
        left.append((rel, sec, c, sym))
    os.remove(tmp)

    lines = ['# kernel tools/rtsram.py: the scheduler in the SRAM this port leaves free', '#']
    for name, *_ in AREAS:
        free = room[name][0]
        if used[name] or free > 0:
            lines.append('# %-8s %6d B free, %6d B to the kernel' % (name, max(free, 0), sum(
                p[3] for p in placed if p[2] == name)))
    lines.append('#')
    for rel, sec, area, c, sym in placed:
        lines.append('%-8s %5d  %s' % (area, c, sym))
    for rel, sec, size, sym in left:
        lines.append('%-8s %5d  %s' % ('SDRAM', size, sym))
    with open(out + '.rtsram.txt', 'w') as f:
        f.write('\n'.join(lines) + '\n')
    code_b = sum(p[3] for p in placed if p[1].startswith('.text.'))
    data_b = sum(p[3] for p in placed) - code_b
    print('rtsram: %d B of the scheduler to SRAM (code %d, data %d), %d items left in the SDRAM%s  (%s)' % (
        code_b + data_b, code_b, data_b, len(left),
        ' (%s gave back)' % ', '.join(dropped) if dropped else '', out + '.rtsram.txt'))


if __name__ == '__main__':
    main()
