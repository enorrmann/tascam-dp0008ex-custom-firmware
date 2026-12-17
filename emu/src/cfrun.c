/* SPDX-License-Identifier: MIT
 * emu/cfrun: run a static ColdFire ELF (linked into the SDRAM's addresses, e.g. -Ttext=0x10000) on the core model,
 * with Linux's write(1) and exit(1) for trap #0, as qemu-m68k runs it: the differential test (tools/difftest).
 *   cfrun [-c] prog.elf     (-c: print the cycles and instructions to stderr at exit) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "elf.h"

int main(int argc, char **argv)
{
    uint32_t entry;
    int a = 1, cyc = 0;
    if (a < argc && !strcmp(argv[a], "-c")) cyc = 1, a++;
    if (a >= argc) { fprintf(stderr, "usage: cfrun [-c] prog.elf\n"); return 2; }
    if (elf_load(argv[a], &entry)) return 2;
    cf_reset(entry, SDRAM_SIZE - 64);
    cpu.sr = 0x2700;
    cpu.vbr = 0x7F0000;                               /* (an exception other than trap #0 stops the run) */
    for (a = 0; a < 256; a++) mem_poke(0x7F0000u + 4u * (uint32_t)a, 0x7F0400u, 4);
    a = argc - 1;
    for (;;) {
        if (mem_peek(cpu.pc, 2) == 0x4E40) {          /* trap #0: a Linux system call (d0; d1 d2 d3) */
            uint32_t n = cpu.d[0];
            if (n == 1) {
                if (cyc) fprintf(stderr, "cfrun: %llu cycles, %llu instructions\n", (unsigned long long)(cpu.t / 10),
                                 (unsigned long long)cpu.insns);
                return (int)cpu.d[1];
            }
            if (n == 4) {
                uint8_t *p = mem_ptr(cpu.d[2], cpu.d[3]);
                if (p) fwrite(p, 1, cpu.d[3], cpu.d[1] == 2 ? stderr : stdout);
                cpu.d[0] = cpu.d[3];
            } else cpu.d[0] = (uint32_t)-38;          /* ENOSYS */
            cpu.pc += 2;
            continue;
        }
        if (!cf_step()) break;
        if (cpu.pc == 0x7F0400u) {
            fprintf(stderr, "cfrun: exception %u at %08x (op %04x)\n", (unsigned)((mem_peek(cpu.a[7], 4) >> 18) & 0xFF),
                    (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op);
            return 3;
        }
    }
    fprintf(stderr, "cfrun: stopped at %08x (op %04x, halted %u)\n", (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op,
            (unsigned)cpu.halted);
    return 3;
}
