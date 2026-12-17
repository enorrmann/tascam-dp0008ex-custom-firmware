/* SPDX-License-Identifier: MIT
 * emu: an ELF32 big-endian (m68k) loader: the allocated sections at their run addresses (VMA: the SRAM sections
 * where the kernel's start.S copies them), the symbols for the harness and the profile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "elf.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

sym_t *syms;
int nsyms;
static sym_t *fsyms;   /* the functions, by address */
static int nfsyms;

static int cmp_sym(const void *a, const void *b)
{
    const sym_t *x = a, *y = b;
    return x->addr < y->addr ? -1 : x->addr > y->addr;
}

int elf_symbols_only;
int elf_load(const char *path, uint32_t *entry)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long n;
    uint32_t shoff, shnum, shentsize, i, strndx;
    if (!f) { perror(path); return -1; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)n);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return -1; }
    fclose(f);
    if (memcmp(b, "\177ELF", 4) || b[4] != 1 || b[5] != 2) { fprintf(stderr, "%s: not ELF32 big endian\n", path); return -1; }
    if (entry) *entry = be32(b + 24);
    shoff = be32(b + 32), shentsize = be16(b + 46), shnum = be16(b + 48), strndx = be16(b + 50);
    (void)strndx;
    for (i = 0; i < shnum; i++) {
        const uint8_t *s = b + shoff + i * shentsize;
        uint32_t type = be32(s + 4), flags = be32(s + 8), addr = be32(s + 12), off = be32(s + 16), size = be32(s + 20);
        if (!(flags & 2) || !size || elf_symbols_only) continue;   /* SHF_ALLOC */
        if (type == 8) {                              /* NOBITS: zero */
            uint8_t *p = mem_ptr(addr, size);
            if (p) memset(p, 0, size);
            else fprintf(stderr, "emu: section at %08x (%u bytes) not in RAM\n", (unsigned)addr, (unsigned)size);
        } else {
            uint8_t *p = mem_ptr(addr, size);
            if (p) memcpy(p, b + off, size);
            else fprintf(stderr, "emu: section at %08x (%u bytes) not in RAM\n", (unsigned)addr, (unsigned)size);
        }
    }
    for (i = 0; i < shnum; i++) {                     /* the symbols */
        const uint8_t *s = b + shoff + i * shentsize;
        if (be32(s + 4) == 2) {                       /* SHT_SYMTAB */
            uint32_t off = be32(s + 16), size = be32(s + 20), link = be32(s + 24), k, cnt = size / 16;
            const uint8_t *st = b + shoff + link * shentsize;
            const char *str = (const char *)b + be32(st + 16);
            syms = realloc(syms, sizeof(sym_t) * (size_t)(nsyms + (int)cnt));
            for (k = 0; k < cnt; k++) {
                const uint8_t *e = b + off + k * 16;
                const char *nm = str + be32(e);
                uint32_t info = e[12];
                if (!*nm || (info & 15) == 4 || (info & 15) == 3) continue;   /* FILE, SECTION */
                syms[nsyms].name = strdup(nm);
                syms[nsyms].addr = be32(e + 4);
                syms[nsyms].size = be32(e + 8);
                syms[nsyms].func = (info & 15) == 2 || ((info & 15) == 0 && be32(e + 4) >= 0x600000u && be32(e + 4) < 0x700000u);
                nsyms++;
            }
        }
    }
    free(b);
    {
        int k;
        nfsyms = 0;
        fsyms = realloc(fsyms, sizeof(sym_t) * (size_t)(nsyms + 1));
        for (k = 0; k < nsyms; k++)
            if (syms[k].func) fsyms[nfsyms++] = syms[k];
        qsort(fsyms, (size_t)nfsyms, sizeof(sym_t), cmp_sym);
    }
    return 0;
}

const sym_t *sym_find(const char *name)
{
    int k;
    for (k = 0; k < nsyms; k++)
        if (!strcmp(syms[k].name, name)) return &syms[k];
    return 0;
}
uint32_t sym_addr(const char *name)
{
    const sym_t *s = sym_find(name);
    if (!s) { fprintf(stderr, "emu: no symbol %s\n", name); exit(2); }
    return s->addr;
}
/* the function holding a: its index in the address order, -1 none */
int sym_func_at(uint32_t a)
{
    int lo = 0, hi = nfsyms - 1, m;
    if (nfsyms == 0 || a < fsyms[0].addr) return -1;
    while (lo < hi) {
        m = (lo + hi + 1) / 2;
        if (fsyms[m].addr <= a) lo = m; else hi = m - 1;
    }
    return lo;
}
const char *sym_func_name(int i) { return i >= 0 && i < nfsyms ? fsyms[i].name : "?"; }
uint32_t sym_func_addr(int i) { return i >= 0 && i < nfsyms ? fsyms[i].addr : 0; }
int sym_nfuncs(void) { return nfsyms; }
