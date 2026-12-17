#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# usbprobe: writes the emulator calibration's micro-benchmarks (bench.c, README.md "Calibration"):
#   genbench.py OUT.S OUT.h
# Each looped test is  bt_NAME(iters, buf): `body` OPS times in a loop run `iters` times (the loop: move.l a2,a0 ;
# PRE ; body x OPS ; subq.l #1,d0 ; bne.w), timed against the same loop with no body ("loop"). The block tests are
# straight-line code called whole (I-cache hits and misses, code in SRAM).
# Registers on entry to the loop: d1 = 1, d2 = 5, d3 = 0, d4 = (a2) (the buffer's first long), d7 = 0, a0 = a2 = buf,
# a1 = bt_tiny (an rts).
import sys

# name, ops, buffer, pre (each pass), body, what
T = [
    ('loop', 0, 'none', '', '', 'the loop alone (move.l a2,a0; subq.l; bne.w): cycles a pass, the baseline'),
    ('tpf', 64, 'none', '', 'tpf', 'tpf (the 1-cycle filler)'),
    ('nop', 64, 'none', '', 'nop', 'nop (waits for the pipeline)'),
    ('add', 64, 'none', '', 'add.l %d1,%d2', 'add.l Dn,Dn'),
    ('addi', 64, 'none', '', 'addi.l #12345,%d2', 'addi.l #imm32,Dn (6 bytes)'),
    ('lsl', 64, 'none', '', 'lsl.l %d1,%d2', 'lsl.l Dn,Dn'),
    ('mulw', 64, 'none', '', 'mulu.w %d1,%d2', 'mulu.w Dn,Dn'),
    ('mull', 64, 'none', '', 'muls.l %d1,%d2', 'muls.l Dn,Dn'),
    ('divw', 64, 'none', '', 'divu.w %d1,%d2', 'divu.w Dn,Dn'),
    ('divl', 64, 'none', '', 'divu.l %d1,%d2', 'divu.l Dn,Dn'),
    ('reml', 64, 'none', '', 'remu.l %d1,%d3:%d2', 'remu.l Dn,Dw:Dx'),
    ('bra', 64, 'none', '', 'bra.s 9f\n\ttpf\n9:', 'bra.s taken (forward) + the tpf it skips is not run'),
    ('bne_nt', 64, 'none', 'tst.l %d7', 'bne.w 9f\n9:', 'bne.w forward, not taken (predicted)'),
    ('beq_t', 64, 'none', 'tst.l %d7', 'beq.w 9f\n\ttpf\n9:', 'beq.w forward, taken (mispredicted)'),
    ('bsr', 64, 'none', '', 'bsr.w bt_tiny', 'bsr.w + rts'),
    ('jsr', 64, 'none', '', 'jsr (%a1)', 'jsr (An) + rts'),
    ('macl', 64, 'none', '', 'mac.l %d1,%d2,%acc0', 'mac.l (EMAC) back to back'),
    ('macw', 64, 'none', '', 'mac.w %d1u,%d2l,%acc0', 'mac.w back to back'),
    ('mac_ld_sram', 64, 'sram', '', 'mac.l %d1,%d2,(%a0)+,%d3,%acc0', 'mac.l with a load, SRAM'),
    ('mac_ld_sdram', 64, 'sdram', '', 'mac.l %d1,%d2,(%a0)+,%d3,%acc0', 'mac.l with a load, SDRAM'),
    ('mac_movclr', 32, 'none', '', 'mac.l %d1,%d2,%acc0\n\tmovclr.l %acc0,%d3', 'mac.l then movclr.l (the pair)'),
    ('mac_movacc', 32, 'none', '', 'mac.l %d1,%d2,%acc0\n\tmove.l %acc0,%d3', 'mac.l then move.l acc0 (the pair)'),
    ('mac4_movclr', 16, 'none', '',
     'mac.l %d1,%d2,%acc0\n\tmac.l %d1,%d2,%acc0\n\tmac.l %d1,%d2,%acc0\n\tmac.l %d1,%d2,%acc0\n\tmovclr.l %acc0,%d3',
     '4 mac.l then movclr.l (one group)'),
    ('rd_sram_l', 64, 'sram', '', 'move.l (%a0),%d3', 'load long, SRAM0'),
    ('rd_sram_w', 64, 'sram', '', 'move.w (%a0),%d3', 'load word, SRAM0'),
    ('rd_sram_dep', 64, 'sram', '', 'move.l (%a0),%d3\n\tadd.l %d3,%d2', 'load long SRAM0 + add using it (the pair)'),
    ('rd_sdram_l', 64, 'sdram', '', 'move.l (%a0),%d3', 'load long, SDRAM, same address'),
    ('rd_sdram_w', 64, 'sdram', '', 'move.w (%a0),%d3', 'load word, SDRAM'),
    ('rd_sdram_b', 64, 'sdram', '', 'move.b (%a0),%d3', 'load byte, SDRAM'),
    ('rd_sdram_seq', 64, 'sdram', '', 'move.l (%a0)+,%d3', 'load long, SDRAM, sequential'),
    ('rd_sdram_dep', 64, 'sdram', '', 'move.l (%a0),%d3\n\tadd.l %d3,%d2', 'load long SDRAM + add using it (the pair)'),
    ('rd_sdram_s1k', 64, 'sdram', '', 'move.l (%a0),%d3\n\tlea 1024(%a0),%a0', 'load long SDRAM, 1 KB stride (+ lea)'),
    ('rd_sdram_s4k', 32, 'sdram', '', 'move.l (%a0),%d3\n\tlea 4096(%a0),%a0', 'load long SDRAM, 4 KB stride (+ lea)'),
    ('lea', 64, 'none', '', 'lea 1024(%a0),%a0', 'lea d16(An),An (for the strides)'),
    ('movem_sram', 32, 'sram', '', 'movem.l (%a0),%d3-%d6', 'movem.l of 4 longs, SRAM0'),
    ('movem_sdram', 32, 'sdram', '', 'movem.l (%a0),%d3-%d6', 'movem.l of 4 longs, SDRAM'),
    ('movem_sdram_mis', 32, 'sdram', '', 'movem.l 12(%a0),%d3-%d6', 'movem.l of 4 longs, SDRAM, across a 16-byte line'),
    ('movem_sdram_12', 16, 'sdram', '', 'movem.l (%a0),%d1-%d7/%a1/%a3-%a6', 'movem.l of 12 longs, SDRAM, from a line (3 lines)'),
    ('movem_sdram_12m4', 16, 'sdram', '', 'movem.l 4(%a0),%d1-%d7/%a1/%a3-%a6', 'movem.l of 12 longs, SDRAM, from 4 mod 16 (2 whole lines inside)'),
    ('movem_sdram_wr', 32, 'sdram', '', 'movem.l %d3-%d6,(%a0)', 'movem.l of 4 longs to SDRAM, on a line'),
    ('movem_sdram_wr_mis', 32, 'sdram', '', 'movem.l %d3-%d6,12(%a0)', 'movem.l of 4 longs to SDRAM, across a line'),
    ('cp_sdram_l', 64, 'sdram', '', 'move.l (%a0)+,(%a0)+', 'copy a long SDRAM to SDRAM, move.l (An)+,(An)+'),
    ('cp_sdram_movem', 16, 'sdram', '', 'movem.l (%a0),%d3-%d6\n\tmovem.l %d3-%d6,16(%a0)\n\tlea 32(%a0),%a0', 'copy 4 longs SDRAM to SDRAM by movem, on lines'),
    ('wr_sram_l', 64, 'sram', '', 'move.l %d1,(%a0)', 'store long, SRAM0, back to back'),
    ('wr_sdram_l', 64, 'sdram', '', 'move.l %d1,(%a0)', 'store long, SDRAM, back to back'),
    ('wr_sdram_seq', 64, 'sdram', '', 'move.l %d1,(%a0)+', 'store long, SDRAM, sequential'),
    ('wr_sdram_w', 64, 'sdram', '', 'move.w %d1,(%a0)', 'store word, SDRAM'),
    ('wr_sdram_sp4', 32, 'sdram', '', 'move.l %d1,(%a0)\n\t' + '\n\t'.join(['add.l %d1,%d2'] * 4),
     'store long SDRAM + 4 adds (the group: the write buffer)'),
    ('wr_sdram_sp16', 16, 'sdram', '', 'move.l %d1,(%a0)\n\t' + '\n\t'.join(['add.l %d1,%d2'] * 16),
     'store long SDRAM + 16 adds (the group)'),
    ('wr_rd_sdram', 32, 'sdram', '', 'move.l %d1,(%a0)\n\tmove.l 4(%a0),%d3', 'store then load SDRAM (the pair)'),
    ('rmw_sdram', 64, 'sdram', '', 'add.l %d1,(%a0)', 'add.l Dn,(An) SDRAM'),
    ('rmw_sram', 64, 'sram', '', 'add.l %d1,(%a0)', 'add.l Dn,(An) SRAM0'),
    ('rd_mbar_w', 64, 'tcn0', '', 'move.w (%a0),%d3', 'read word, MBAR (TCN0)'),
    ('rd_mbar2_l', 64, 'gpio', '', 'move.l (%a0),%d3', 'read long, MBAR2 (GPIO_READ)'),
    ('wr_mbar2_l', 64, 'gpout', '', 'move.l %d4,(%a0)', 'write long, MBAR2 (GPIO_OUT, its own value)'),
]

# straight-line blocks: name, instructions, what
BLK = [
    ('blk4k', 2048, 'add.l, 4 KB of code from SDRAM, warm (I-cache hits): cycles an instruction'),
    ('blk16k', 8192, 'add.l, 16 KB of code from SDRAM (each 16-byte line misses): cycles an instruction'),
    ('blk_sram', 256, 'add.l, 512 bytes of code copied to SRAM0: cycles an instruction'),
]

BUF = {'none': 0, 'sram': 1, 'sdram': 2, 'tcn0': 3, 'gpio': 4, 'gpout': 5}


def main():
    s, h = [], []
    s.append('/* generated by tools/genbench.py: do not edit */')
    s.append('\t.text')
    s.append('\t.global bt_tiny\n\t.balign 4\nbt_tiny:\n\trts')
    for name, ops, buf, pre, body, what in T:
        s.append(f'\n/* {what} */')
        s.append(f'\t.global bt_{name}\n\t.type bt_{name},@function\n\t.balign 16\nbt_{name}:')
        s.append('\tlea -44(%sp),%sp\n\tmovem.l %d2-%d7/%a2-%a6,(%sp)')
        s.append('\tmove.l 48(%sp),%d0\n\tmove.l 52(%sp),%a2')
        s.append('\tmoveq #1,%d1\n\tmoveq #5,%d2\n\tmoveq #0,%d3\n\tmoveq #0,%d7\n\tlea bt_tiny,%a1')
        s.append('\tmove.l (%a2),%d4' if buf != 'none' else '\tmoveq #0,%d4')
        s.append('\t.balign 4\n1:\n\tmove.l %a2,%a0')
        if pre:
            s.append('\t' + pre)
        for _ in range(ops):
            s.append('\t' + body)
        s.append('\tsubq.l #1,%d0\n\tbne.w 1b')
        s.append('\tmovem.l (%sp),%d2-%d7/%a2-%a6\n\tlea 44(%sp),%sp\n\trts')
    for name, n, what in BLK:
        s.append(f'\n/* {what} */')
        s.append(f'\t.global bt_{name}\n\t.type bt_{name},@function\n\t.balign 16\nbt_{name}:')
        s.append(f'\t.rept {n}\n\tadd.l %d0,%d1\n\t.endr\n\trts')
        s.append(f'\t.global bt_{name}_end\nbt_{name}_end:')
    open(sys.argv[1], 'w').write('\n'.join(s) + '\n')

    h.append('/* generated by tools/genbench.py: do not edit */')
    for name, *_ in T:
        h.append(f'void bt_{name}(uint32_t iters, void *buf);')
    for name, *_ in BLK:
        h.append(f'void bt_{name}(void);\nextern const char bt_{name}_end[];')
    h.append('static const struct bt BT[] = {')
    for name, ops, buf, pre, body, what in T:
        h.append(f'    {{"{name}", bt_{name}, {ops}, {BUF[buf]}, "{what}"}},')
    h.append('};')
    h.append('static const struct bblk BB[] = {')
    for name, n, what in BLK:
        h.append(f'    {{"{name}", bt_{name}, bt_{name}_end, {n}, "{what}"}},')
    h.append('};')
    open(sys.argv[2], 'w').write('\n'.join(h) + '\n')


main()
