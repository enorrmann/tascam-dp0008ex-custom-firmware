/* SPDX-License-Identifier: MIT
 * emu: the MCF5249's core. ColdFire V2, ISA_A (as gcc -mcpu=5249 emits) + the hardware divide + the EMAC, with the
 * time each instruction takes: the MCF5249 UM's tables (§3.6-3.10, zero wait state), plus what the memory adds (the
 * SDRAM has no data cache: drd 25.6 cycles on the chip) and the I-cache's misses (direct mapped, 512 x 16 bytes,
 * §5.2), plus the EMAC's latency (a MAC's result read at once: 5.2 cycles on the chip). README.md. */
#include <stdlib.h>
#include <string.h>
#include "cf.h"

cf_timing_t cf_t = {
    /* usbprobe/ref/EMUCAL.TXT (the chip, 2026-12-14): rd_sdram_l 24.2, _w 22.2, wr_sdram_l 18.1, movem_sdram 36.3,
     * rd_mbar 12, wr_mbar2 8, divl 35 */
    .sdram_rd_l = 222, .sdram_rd_w = 192, .sdram_wr = 180, .sdram_burst = 30, .sdram_wr_burst = 30, .ic_hit = 15,
    .io_rd = 90, .io_wr = 50, .flash_rd = 100,
    .ic_miss = 240, .ic_burst = 40, .ic_flash_miss = 400, .ib = 3, .kbus = 1,
    .emac_lat = 40, .div_l = 350, .div_w = 200, .mul_l = 40, .mul_w = 40,
    .store_stall = 20, .ic_on = 1, .ifp = 1,
};

static const struct { const char *n; int *v; } TP[] = {
    {"sdram_rd_l", &cf_t.sdram_rd_l}, {"sdram_rd_w", &cf_t.sdram_rd_w}, {"sdram_wr", &cf_t.sdram_wr},
    {"sdram_burst", &cf_t.sdram_burst}, {"sdram_wr_burst", &cf_t.sdram_wr_burst}, {"ic_hit", &cf_t.ic_hit},
    {"io_rd", &cf_t.io_rd}, {"io_wr", &cf_t.io_wr}, {"flash_rd", &cf_t.flash_rd},
    {"ic_miss", &cf_t.ic_miss}, {"ic_burst", &cf_t.ic_burst}, {"ic_flash_miss", &cf_t.ic_flash_miss},
    {"ib", &cf_t.ib}, {"kbus", &cf_t.kbus}, {"emac_lat", &cf_t.emac_lat},
    {"div_l", &cf_t.div_l}, {"div_w", &cf_t.div_w}, {"mul_l", &cf_t.mul_l}, {"mul_w", &cf_t.mul_w},
    {"store_stall", &cf_t.store_stall}, {"ic_on", &cf_t.ic_on}, {"ifp", &cf_t.ifp},
};
int cf_timing_set(const char *nv)
{
    size_t i;
    const char *e = strchr(nv, '=');
    if (!e) return 0;
    for (i = 0; i < sizeof TP / sizeof TP[0]; i++)
        if (strlen(TP[i].n) == (size_t)(e - nv) && !strncmp(TP[i].n, nv, (size_t)(e - nv))) {
            *TP[i].v = atoi(e + 1);
            return 1;
        }
    return 0;
}
void cf_timing_print(FILE *f)
{
    size_t i;
    for (i = 0; i < sizeof TP / sizeof TP[0]; i++)
        fprintf(f, "%s%s=%d", i ? " " : "", TP[i].n, *TP[i].v);
    fprintf(f, "\n");
}

uint8_t mem_sdram[SDRAM_SIZE], mem_sram0[SRAM0_SIZE], mem_sram1[SRAM1_SIZE], mem_flash[FLASH_SIZE];
static uint32_t io_none_rd(uint32_t a, int s) { (void)a, (void)s; return 0; }
static void io_none_wr(uint32_t a, uint32_t v, int s) { (void)a, (void)v, (void)s; }
io_rd_fn cf_io_rd = io_none_rd;
io_wr_fn cf_io_wr = io_none_wr;
cf_cpu_t cpu;
icache_t ic;
prof_fn cf_prof;
uint32_t cf_stop_pc = 1;   /* odd: never */

/* ---------------------------------------------------------------- memory */
enum { R_SDRAM, R_SRAM0, R_SRAM1, R_FLASH, R_IO, R_NONE };
int cf_dsp_mem;   /* 1: the effects DSP's memory map, 0x700000..0x71FFFF = its 128 KB of SRAM (dspbench) */
static int region(uint32_t a, uint8_t **p)
{
    if (cf_dsp_mem && a - 0x700000u < 0x20000u) { *p = mem_sdram + a; return R_SRAM1; }
    if (a < SDRAM_SIZE) { *p = mem_sdram + a; return R_SDRAM; }
    if (a - SRAM0_BASE < SRAM0_SIZE) { *p = mem_sram0 + (a - SRAM0_BASE); return R_SRAM0; }
    if (a - SRAM1_BASE < SRAM1_SIZE) { *p = mem_sram1 + (a - SRAM1_BASE); return R_SRAM1; }
    if (a - FLASH_BASE < FLASH_SIZE) { *p = mem_flash + (a - FLASH_BASE); return R_FLASH; }
    if ((a & 0xFFFF0000u) == MBAR_BASE || (a & 0xFFFF0000u) == MBAR2_BASE) { *p = 0; return R_IO; }
    *p = 0;
    return R_NONE;
}
static uint32_t get(const uint8_t *p, int s)
{
    return s == 1 ? p[0] : s == 2 ? (uint32_t)p[0] << 8 | p[1] : (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void put(uint8_t *p, uint32_t v, int s)
{
    if (s == 1) p[0] = (uint8_t)v;
    else if (s == 2) p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v;
    else p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
}
uint8_t *mem_ptr(uint32_t a, uint32_t n)
{
    uint8_t *p, *q;
    int r = region(a, &p);
    if (r == R_IO || r == R_NONE || !n) return p;
    if (region(a + n - 1u, &q) != r) return 0;
    return p;
}
uint32_t mem_peek(uint32_t a, int s)
{
    uint8_t *p;
    int r = region(a, &p);
    if (r == R_IO || r == R_NONE) return 0;
    return get(p, s);
}
void mem_poke(uint32_t a, uint32_t v, int s)
{
    uint8_t *p;
    int r = region(a, &p);
    if (r != R_IO && r != R_NONE) put(p, v, s);
}
static uint32_t n_bus_err;
static void bus_error(uint32_t a, int wr)
{
    if (n_bus_err++ < 20)
        fprintf(stderr, "emu: %s of unmapped %08x at pc %08x\n", wr ? "write" : "read", (unsigned)a, (unsigned)cpu.fault_pc);
}
/* UM Table 3-9: a misaligned operand is split into aligned pieces; the extra cycles, and the pieces */
static int misaligned_extra(uint32_t a, int s, int wr)
{
    if (s == 2 && (a & 1)) return wr ? 10 : 20;
    if (s == 4 && (a & 1)) return wr ? 20 : 30;
    if (s == 4 && (a & 2)) return wr ? 10 : 20;
    return 0;
}
static int pieces(uint32_t a, int s) { return s == 1 ? 1 : s == 2 ? 1 + (int)(a & 1) : (a & 1) ? 3 : (a & 2) ? 2 : 1; }
static int movem_burst;      /* a movem.l read on the 2nd-4th longword of a 16-byte line the movem covers whole: the core
                              * bursts whole lines only (chip: 4 longs across a line 91.9 cycles, 4 single loads; on a
                              * line 36.3: usbprobe movem_sdram_mis, movem_sdram_12m4) */
static uint32_t kbus_t;      /* tenths the operand accesses held the core's local bus in this instruction */
static uint64_t ebus_free;   /* the SDRAM controller busy until (buffered writes) */
uint32_t cf_watch = 1;
mis_fn cf_mis;
uint32_t cf_movem_lost(uint32_t a, uint32_t cnt)     /* the line bursts a movem.l of cnt longs at a loses against a on a line */
{
    uint32_t got = 0, x;
    for (x = a; x < a + 4u * cnt; x += 4)
        got += (x & 15) && (x & ~15u) >= a && (x & ~15u) + 16 <= a + 4u * cnt;
    return 3u * (cnt / 4u) - got;
}                                       /* EMU_MISALIGN: each misaligned SDRAM / SRAM operand */
sdram_fn cf_sdram_hook;
uint32_t cf_ifstall;
uint64_t cf_dacc[2][2];                              /* [0 SDRAM, 1 SRAM][rd, wr]: the data accesses, while cf_mis is set */
static void mis_note(int r, uint32_t a, int s, int wr, uint32_t pen)
{
    int k = r == R_SDRAM ? 0 : 1;
    cf_dacc[k][wr]++;
    if (pieces(a, s) > 1) cf_mis(cpu.fault_pc, a, s, wr, k, pen);
}
uint32_t mem_rd(uint32_t a, int s)
{
    uint8_t *p;
    int r = region(a, &p);
    if (cf_mis && (r == R_SDRAM || r == R_SRAM0 || r == R_SRAM1))
        mis_note(r, a, s, 0, r == R_SDRAM && !movem_burst ? (uint32_t)(pieces(a, s) * cf_t.sdram_rd_w + misaligned_extra(a, s, 0) -
                                                         (s == 4 ? cf_t.sdram_rd_l : cf_t.sdram_rd_w))
                                                       : (uint32_t)misaligned_extra(a, s, 0));
    switch (r) {
    case R_SDRAM: {
        int n = pieces(a, s);
        uint64_t w = ebus_free > cpu.t ? ebus_free - cpu.t : 0, c;
        c = w + (uint64_t)(movem_burst && n == 1 ? cf_t.sdram_burst :
                           n == 1 ? (s == 4 ? cf_t.sdram_rd_l : cf_t.sdram_rd_w) : n * cf_t.sdram_rd_w + misaligned_extra(a, s, 0));
        cpu.t += c;
        kbus_t += (uint32_t)c + 10;
        if (cf_sdram_hook) cf_sdram_hook(cpu.fault_pc, a, s, 0, (uint32_t)c);
        return get(p, s);
    }
    case R_SRAM0: case R_SRAM1: cpu.t += (uint64_t)misaligned_extra(a, s, 0); kbus_t += 10u * (uint32_t)pieces(a, s); return get(p, s);
    case R_FLASH: cpu.t += (uint64_t)cf_t.flash_rd; kbus_t += (uint32_t)cf_t.flash_rd + 10; return get(p, s);
    case R_IO: cpu.t += (uint64_t)cf_t.io_rd; kbus_t += (uint32_t)cf_t.io_rd + 10; return cf_io_rd(a, s);
    default: bus_error(a, 0); return 0;
    }
}
static int stored;   /* this instruction wrote memory (the consecutive-store stall) */
void mem_wr(uint32_t a, uint32_t v, int s)
{
    uint8_t *p;
    if ((a & ~3u) == cf_watch) fprintf(stderr, "watch: %08x <- %08x (%d) at pc %08x\n", (unsigned)a, (unsigned)v, s, (unsigned)cpu.fault_pc);
    if (!stored) {
        stored = 1;
        if (cpu.t < cpu.store_free) cpu.t = cpu.store_free;
    }
    int r = region(a, &p);
    if (cf_mis && (r == R_SDRAM || r == R_SRAM0 || r == R_SRAM1))      /* SDRAM: the extra pieces keep the bus busy */
        mis_note(r, a, s, 1, (uint32_t)misaligned_extra(a, s, 1) + (r == R_SDRAM ? (uint32_t)((pieces(a, s) - 1) * cf_t.sdram_wr) : 0u));
    switch (r) {
    case R_SDRAM: {                                   /* buffered (CACR DBWE): waits only for the previous one */
        int n = pieces(a, s);
        uint64_t w = ebus_free > cpu.t ? ebus_free - cpu.t : 0;
        cpu.t += w + (uint64_t)misaligned_extra(a, s, 1);
        kbus_t += (uint32_t)w + 10u * (uint32_t)n;
        if (cf_sdram_hook) cf_sdram_hook(cpu.fault_pc, a, s, 1, (uint32_t)(w + (uint64_t)misaligned_extra(a, s, 1)));
        ebus_free = cpu.t + (uint64_t)(movem_burst && n == 1 ? cf_t.sdram_wr_burst : cf_t.sdram_wr * n);   /* movem: lines burst too */
        put(p, v, s);
        return;
    }
    case R_SRAM0: case R_SRAM1: cpu.t += (uint64_t)misaligned_extra(a, s, 1); kbus_t += 10u * (uint32_t)pieces(a, s); put(p, v, s); return;
    case R_FLASH: return;
    case R_IO: cpu.t += (uint64_t)cf_t.io_wr; kbus_t += (uint32_t)cf_t.io_wr + 10; cf_io_wr(a, v, s); return;
    default: bus_error(a, 1); return;
    }
}

/* ---------------------------------------------------------------- the instruction fetch: the IFP, its buffer, the I-cache
 * The IFP fetches a longword a cycle (an I-cache hit, or SRAM) into the instruction buffer, at most cf_t.ib longwords
 * ahead of the OEP, in the cycles the operand accesses leave it the core's local bus. The OEP starts an instruction
 * when its opword and extension words are in the buffer (the UM's tables assume they always are: §3.6.1). After a
 * change of flow the fetch starts over at the target; the target's first longword is in the tables' branch times. A
 * miss fetches the critical longword first (ic_miss), then the rest of the line through the fill buffer (ic_burst
 * each), the order of UM §5.3.5; the line is in the cache after. */
int cf_cacr_ic;
void ic_invalidate(void) { memset(ic.valid, 0, sizeof ic.valid); }
static uint32_t if_pos, if_part, if_cost, oep_pos, next_seq = 1, fill_line = 1, fill_mask;
static uint64_t if_stall;   /* the OEP waited for the fetch in this instruction */
static uint32_t lw_cost(uint32_t a)
{
    uint8_t *p;
    int r = region(a, &p);
    uint32_t l = a & ~15u, i = (l >> 4) & 511u, bit = 1u << ((a >> 2) & 3);
    if (r != R_SDRAM && r != R_FLASH) { ic.sram_lw++; return 10; }
    ic.sdram_lw++;
    if (!cf_t.ic_on) return 10;
    if (cf_cacr_ic && !(cpu.cacr & 0x80000000u))       /* the cache off (CACR CENB): every longword from memory */
        return (uint32_t)(r == R_FLASH ? cf_t.ic_flash_miss : cf_t.ic_miss);
    if (l == fill_line) {                             /* the line being filled: each next longword as it arrives */
        if (fill_mask & bit) return (uint32_t)cf_t.ic_hit;
        fill_mask |= bit;
        if (fill_mask == 15) fill_line = 1;
        return (uint32_t)(cf_t.ic_burst > 10 ? cf_t.ic_burst : 10);
    }
    if (ic.valid[i] && ic.tag[i] == l) { ic.hits++; return (uint32_t)cf_t.ic_hit; }
    ic.misses++;
    ic.valid[i] = 1, ic.tag[i] = l;
    fill_line = l, fill_mask = bit;
    return (uint32_t)(r == R_FLASH ? cf_t.ic_flash_miss : cf_t.ic_miss);
}
static void ifp_run(uint64_t avail)                   /* the IFP's work in avail tenths of free local bus */
{
    while (avail > 0) {
        if (if_pos - oep_pos >= (uint32_t)cf_t.ib * 4u) return;   /* the buffer is full: it waits */
        if (!if_cost) if_cost = lw_cost(if_pos);
        if (avail >= if_cost - if_part) { avail -= if_cost - if_part; if_pos += 4; if_part = if_cost = 0; }
        else { if_part += (uint32_t)avail; return; }
    }
}
static void ifp_begin(uint32_t at)                    /* an instruction starts at at */
{
    if_stall = 0;
    if (at != next_seq) {                             /* a change of flow: the fetch starts over */
        uint32_t c;
        if_part = if_cost = 0;
        c = lw_cost(at & ~3u);                        /* the first longword: in the branch's time, when it hits */
        if_stall = c > (uint32_t)cf_t.ic_hit ? c - (uint32_t)cf_t.ic_hit : 0;   /* (a hit: in the branch's time) */
        if_pos = (at & ~3u) + 4;
    }
    oep_pos = at & ~3u;
}
static void ifp_need(uint32_t a)                      /* the OEP needs the word at a: wait for it */
{
    while (if_pos <= a) {
        if (!if_cost) if_cost = lw_cost(if_pos);
        if_stall += if_cost - if_part;
        cpu.t += if_cost - if_part;
        if_pos += 4, if_part = if_cost = 0;
    }
}
static uint32_t pc;   /* the fetch pointer of the instruction being decoded */
static uint32_t ifetch16(void)
{
    uint8_t *p;
    uint32_t v;
    if (cf_t.ifp) ifp_need(pc);
    else if ((pc & 15u) == 0 || pc == cpu.fault_pc) {     /* (no IFP model: a miss costs its line, at once) */
        uint32_t c = lw_cost(pc & ~3u);
        if (c > 10) cpu.t += c;
    }
    if (region(pc, &p) == R_IO || !p) { bus_error(pc, 0); v = 0x4AFC; }   /* illegal */
    else v = get(p, 2);
    pc += 2;
    return v;
}
static uint32_t ifetch32(void) { uint32_t h = ifetch16(); return h << 16 | ifetch16(); }

/* ---------------------------------------------------------------- flags */
#define CC_C 1u
#define CC_V 2u
#define CC_Z 4u
#define CC_N 8u
#define CC_X 16u
static uint32_t msb(int s) { return s == 1 ? 0x80u : s == 2 ? 0x8000u : 0x80000000u; }
static uint32_t szmask(int s) { return s == 1 ? 0xFFu : s == 2 ? 0xFFFFu : 0xFFFFFFFFu; }
static void set_nz(uint32_t r, int s)
{
    r &= szmask(s);
    cpu.sr = (cpu.sr & ~(CC_N | CC_Z | CC_V | CC_C)) | (r & msb(s) ? CC_N : 0) | (r ? 0 : CC_Z);
}
static uint32_t do_add(uint32_t d, uint32_t s, int sz, int x, int setx, int addx)
{
    uint32_t m = szmask(sz), r = (d + s + (uint32_t)x) & m, ccr = cpu.sr;
    uint64_t full = (uint64_t)(d & m) + (s & m) + (uint32_t)x;
    uint32_t c = (full >> (sz * 8)) & 1u, v = (~(d ^ s) & (d ^ r)) & msb(sz);
    ccr &= ~(CC_N | CC_V | CC_C | (setx ? CC_X : 0u));
    if (addx) { if (r) ccr &= ~CC_Z; }
    else ccr = (ccr & ~CC_Z) | (r ? 0 : CC_Z);
    ccr |= (r & msb(sz) ? CC_N : 0) | (v ? CC_V : 0) | (c ? CC_C : 0) | (setx && c ? CC_X : 0);
    cpu.sr = ccr;
    return r;
}
static uint32_t do_sub(uint32_t d, uint32_t s, int sz, int x, int setx, int subx)
{
    uint32_t m = szmask(sz), r = (d - s - (uint32_t)x) & m, ccr = cpu.sr;
    uint32_t c = ((uint64_t)(s & m) + (uint32_t)x) > (d & m), v = ((d ^ s) & (d ^ r)) & msb(sz);
    ccr &= ~(CC_N | CC_V | CC_C | (setx ? CC_X : 0u));
    if (subx) { if (r) ccr &= ~CC_Z; }
    else ccr = (ccr & ~CC_Z) | (r ? 0 : CC_Z);
    ccr |= (r & msb(sz) ? CC_N : 0) | (v ? CC_V : 0) | (c ? CC_C : 0) | (setx && c ? CC_X : 0);
    cpu.sr = ccr;
    return r;
}
static int cond(int c)
{
    uint32_t f = cpu.sr;
    int C = f & CC_C ? 1 : 0, V = f & CC_V ? 1 : 0, Z = f & CC_Z ? 1 : 0, N = f & CC_N ? 1 : 0;
    switch (c) {
    case 0: return 1;
    case 1: return 0;
    case 2: return !C && !Z;   /* hi */
    case 3: return C || Z;     /* ls */
    case 4: return !C;         /* cc */
    case 5: return C;          /* cs */
    case 6: return !Z;
    case 7: return Z;
    case 8: return !V;
    case 9: return V;
    case 10: return !N;
    case 11: return N;
    case 12: return N == V;
    case 13: return N != V;
    case 14: return !Z && N == V;
    default: return Z || N != V;
    }
}

/* ---------------------------------------------------------------- effective addresses */
/* kind: 0 a register, 1 an immediate, 2 memory, 3 memory indexed (the tables' columns) */
typedef struct { int kind; uint32_t addr; int mode, reg; uint32_t imm; } ea_t;
static uint32_t rreg(int r) { return r < 8 ? cpu.d[r] : cpu.a[r - 8]; }
static void decode_ea(ea_t *e, int mode, int reg, int sz)
{
    e->mode = mode, e->reg = reg;
    switch (mode) {
    case 0: case 1: e->kind = 0; return;
    case 2: e->kind = 2; e->addr = cpu.a[reg]; return;
    /* (A7 as any other register: CFPRM §2.2.5, no 68000 rule for bytes; gcc pushes a byte as move.b + subq #3) */
    case 3: e->kind = 2; e->addr = cpu.a[reg]; cpu.a[reg] += (uint32_t)sz; return;
    case 4: e->kind = 2; cpu.a[reg] -= (uint32_t)sz; e->addr = cpu.a[reg]; return;
    case 5: e->kind = 2; e->addr = cpu.a[reg] + (uint32_t)(int32_t)(int16_t)ifetch16(); return;
    case 6: {
        uint32_t base = cpu.a[reg], ext = ifetch16(), x = rreg((int)(ext >> 12) & 15);
        if (!(ext & 0x800)) x = (uint32_t)(int32_t)(int16_t)x;
        e->kind = 3;
        e->addr = base + (uint32_t)(int32_t)(int8_t)ext + (x << ((ext >> 9) & 3));
        return;
    }
    default:
        switch (reg) {
        case 0: e->kind = 2; e->addr = (uint32_t)(int32_t)(int16_t)ifetch16(); return;
        case 1: e->kind = 2; e->addr = ifetch32(); return;
        case 2: { uint32_t b = pc; e->kind = 2; e->addr = b + (uint32_t)(int32_t)(int16_t)ifetch16(); return; }
        case 3: {
            uint32_t b = pc, ext = ifetch16(), x = rreg((int)(ext >> 12) & 15);
            if (!(ext & 0x800)) x = (uint32_t)(int32_t)(int16_t)x;
            e->kind = 3;
            e->addr = b + (uint32_t)(int32_t)(int8_t)ext + (x << ((ext >> 9) & 3));
            return;
        }
        case 4:
            e->kind = 1;
            e->imm = sz == 4 ? ifetch32() : sz == 2 ? ifetch16() : (ifetch16() & 0xFF);
            return;
        default: e->kind = 1; e->imm = 0; cpu.halted = 2; return;
        }
    }
}
static uint32_t ea_rd(const ea_t *e, int sz)
{
    switch (e->mode) {
    case 0: return cpu.d[e->reg] & szmask(sz);
    case 1: return cpu.a[e->reg] & szmask(sz);
    default: return e->kind == 1 ? e->imm & szmask(sz) : mem_rd(e->addr, sz);
    }
}
static void ea_wr(const ea_t *e, uint32_t v, int sz)
{
    if (e->mode == 0) {
        uint32_t m = szmask(sz);
        cpu.d[e->reg] = (cpu.d[e->reg] & ~m) | (v & m);
    } else if (e->mode == 1)
        cpu.a[e->reg] = v;
    else if (e->kind != 1)
        mem_wr(e->addr, v, sz);
}

/* ---------------------------------------------------------------- the EMAC (CFPRM ch. 6; emacsim's model) */
static int64_t sext48(int64_t v) { return (int64_t)((uint64_t)v << 16) >> 16; }
static int frac(void) { return (cpu.macsr >> 5) & 1; }
/* the scale factor (ext bits 10-9: 01 <<, 11 >>). Fractional <<: the MCF5249 does not shift (the boot probe
 * "sf 02000000 20000000 ffffffff 0010d439", PORTING.md). The rest (fractional >>, integer << >>, the .w forms) is
 * the manual's reading, not measured on the chip: counted in emac_sf, as emacsim counts it unsupported */
uint32_t cf_emac_sf_unmeasured;
static int64_t emac_prod(int32_t y, int32_t x, int word, int sf)
{
    int64_t p = (int64_t)y * x;
    if (word) {
        if (sf) cf_emac_sf_unmeasured++;
        if (frac()) p <<= 9;
        if (sf == 1) p <<= 1;
        if (sf == 3) p >>= 1;
        return sext48(p);
    }
    if (sf == 3 || (sf && !frac())) cf_emac_sf_unmeasured++;
    if (frac()) return p >> (sf == 3 ? 24 : 23);
    if (sf == 1) p <<= 1;
    if (sf == 3) p >>= 1;
    return (int64_t)((uint64_t)p << 24) >> 24;     /* the low 40 bits */
}
static uint32_t acc_read(int n)
{
    int64_t v = cpu.acc[n];
    return frac() ? (uint32_t)(v >> 8) : (uint32_t)v;
}
static void emac_check(void)
{
    if (cpu.macsr & 0xD0u) cpu.emac_bad++;   /* OMC, S/U, R/T: not modelled */
}
static void emac_wait(int n)             /* a read of ACCn waits for its MACs */
{
    if (cpu.t < cpu.acc_ready[n]) cpu.t = cpu.acc_ready[n];
}
static void emac_wait_all(void)
{
    int n;
    for (n = 0; n < 4; n++) emac_wait(n);
}
/* the physical accumulator: ACCn (32 bits) and its extension bytes (ACCEXT01 / 23: upper, lower), whatever the
 * mode; acc[] holds the value as the current mode reads it (integer: ext16:acc32; fractional: up8:acc32:low8) */
static void acc_phys(int n, uint32_t *a32, uint32_t *up, uint32_t *lo)
{
    uint64_t v = (uint64_t)cpu.acc[n];
    *up = (uint32_t)(v >> 40) & 0xFFu;
    if (frac()) *a32 = (uint32_t)(v >> 8), *lo = (uint32_t)v & 0xFFu;
    else *a32 = (uint32_t)v, *lo = (uint32_t)(v >> 32) & 0xFFu;
}
static void acc_set_phys(int n, uint32_t a32, uint32_t up, uint32_t lo, int fr)
{
    uint64_t v = fr ? (uint64_t)up << 40 | (uint64_t)a32 << 8 | lo : (uint64_t)up << 40 | (uint64_t)lo << 32 | a32;
    cpu.acc[n] = sext48((int64_t)v);
}
static void macsr_write(uint32_t v)        /* a change of F/I keeps the accumulators' bits (the port's context save) */
{
    int n, fr = (int)(v >> 5) & 1;
    if (fr != frac())
        for (n = 0; n < 4; n++) {
            uint32_t a, u, l;
            acc_phys(n, &a, &u, &l);
            acc_set_phys(n, a, u, l, fr);
        }
    cpu.macsr = v & 0xFFu;
}
/* returns the base time of the instruction (tenths) */
static int op_emac(uint32_t op, uint64_t t0)
{
    if (op & 0x100) {                                     /* the MOVE group: one word (+ an immediate) */
        uint32_t sub = (op >> 6) & 3, reg = op & 15;
        if (!(op & 0x800)) {                              /* an accumulator: bits 10-9 */
            int n = (int)(op >> 9) & 3;
            if (sub == 0 && ((op >> 3) & 7) == 2) {      /* move.l ACCy,ACCx (a111: acc1 -> acc0) */
                int y = (int)(op & 3);
                emac_wait(y);
                cpu.acc[n] = cpu.acc[y];
                cpu.acc_ready[n] = cpu.t + (uint64_t)cf_t.emac_lat;
                return 10;
            }
            if (sub == 0) {                               /* move.l <ea>,ACCn */
                int32_t y;
                if (((op >> 3) & 7) == 7 && (op & 7) == 4) y = (int32_t)ifetch32();
                else y = (int32_t)rreg((int)reg);
                emac_check();
                cpu.acc[n] = frac() ? sext48((int64_t)y << 8) : (int64_t)y;
                cpu.acc_ready[n] = cpu.t + (uint64_t)cf_t.emac_lat;
                return 10;
            }
            if (sub == 2 || sub == 3) {                   /* move.l ACCn,Rx / movclr.l */
                uint32_t v;
                emac_wait(n);
                v = acc_read(n);
                if ((op & 15) < 8) cpu.d[op & 7] = v; else cpu.a[op & 7] = v;
                if (sub == 3) cpu.acc[n] = 0;
                return 10;
            }
        } else {
            uint32_t which = (op >> 9) & 3;               /* 0 MACSR, 1 ACCEXT01, 2 MASK, 3 ACCEXT23 */
            if (sub == 0) {
                uint32_t v = (((op >> 3) & 7) == 7 && (op & 7) == 4) ? ifetch32() : rreg((int)reg);
                emac_wait_all();
                if (which == 0) macsr_write(v);
                else if (which == 2) cpu.mask = v & 0xFFFFu;
                else {                                    /* ACCEXT01 / 23: ACC0 (2) up, low, ACC1 (3) up, low */
                    int a0 = which == 1 ? 0 : 2, k;
                    for (k = 0; k < 2; k++) {
                        uint32_t a, u, l;
                        acc_phys(a0 + k, &a, &u, &l);
                        acc_set_phys(a0 + k, a, v >> (24 - 16 * k) & 0xFFu, v >> (16 - 16 * k) & 0xFFu, frac());
                    }
                }
                return 10;
            }
            if (sub == 2) {
                uint32_t v = 0;
                emac_wait_all();
                if (which == 0) v = cpu.macsr & 0xF0u;      /* flags (N Z V EV) not modelled: 0 (emacsim) */
                else if (which == 2) v = cpu.mask | 0xFFFF0000u;
                else {
                    int a0 = which == 1 ? 0 : 2, k;
                    for (k = 0; k < 2; k++) {
                        uint32_t a, u, l;
                        acc_phys(a0 + k, &a, &u, &l);
                        v |= u << (24 - 16 * k) | l << (16 - 16 * k);
                    }
                }
                if ((op & 15) < 8) cpu.d[op & 7] = v; else cpu.a[op & 7] = v;
                return 10;
            }
            if (sub == 3 && which == 0) {                 /* move.l MACSR,CCR */
                emac_wait_all();
                cpu.sr &= ~0x1Fu;
                return 10;
            }
        }
        cpu.halted = 3;
        return 10;
    }
    {                                                     /* MAC / MSAC, with or without a load: two words */
        uint32_t ext = ifetch16(), mode = (op >> 3) & 7, rx, ry, n, word = !(ext & 0x800), msac = (ext >> 8) & 1;
        t0 = cpu.t;                                       /* (after the fetch waited, if it did) */
        int sf = (int)(ext >> 9) & 3, load = ((op >> 4) & 3) != 0;
        int32_t x, y;
        int64_t p;
        if (!load) {
            rx = ((op >> 9) & 7) | ((op >> 3) & 8);
            ry = op & 15;
            n = ((op >> 7) & 1) | ((ext >> 3) & 2);
        } else {
            rx = (ext >> 12) & 15;
            ry = ext & 15;
            n = (((op >> 7) & 1) ^ 1) | ((ext >> 3) & 2);
        }
        x = (int32_t)rreg((int)rx);
        y = (int32_t)rreg((int)ry);
        if (word) {
            x = (int32_t)(int16_t)((ext & 0x80) ? (uint32_t)x >> 16 : (uint32_t)x);
            y = (int32_t)(int16_t)((ext & 0x40) ? (uint32_t)y >> 16 : (uint32_t)y);
        }
        emac_check();
        p = emac_prod(y, x, (int)word, sf);
        if (msac) p = -p;
        cpu.acc[n] = sext48(cpu.acc[n] + p);
        cpu.acc_ready[n] = t0 + (uint64_t)cf_t.emac_lat;
        if (load) {                                       /* the load, after the operands were read */
            uint32_t an = op & 7, rw = ((op >> 9) & 7) | ((op >> 3) & 8), a = cpu.a[an], v;
            int base = 20;
            if (mode == 4) a -= 4, cpu.a[an] = a;
            if (mode == 5) a += (uint32_t)(int32_t)(int16_t)ifetch16();
            if (ext & 0x20) a &= 0xFFFF0000u | cpu.mask;   /* the MASK (modulo addressing) */
            v = mem_rd(a, 4);
            if (mode == 3) cpu.a[an] = a + 4;
            if (rw < 8) cpu.d[rw] = v; else cpu.a[rw - 8] = v;
            return base;
        }
        return msac && !word ? 30 : 10;                  /* (UM Table 3-13: MSAC.L 3) */
    }
}

/* ---------------------------------------------------------------- exceptions */
void (*cf_exc_hook)(uint32_t vector, uint32_t pc, uint32_t sr);
void cf_exception(uint32_t vector, uint32_t retpc)
{
    uint32_t sr = cpu.sr, sp, fmt;
    if (!(cpu.sr & 0x2000)) {                         /* to supervisor: swap the stacks */
        uint32_t t = cpu.a[7];
        cpu.a[7] = cpu.other_sp;
        cpu.other_sp = t;
    }
    cpu.sr = (cpu.sr | 0x2000) & ~0x8000u;
    sp = cpu.a[7];
    fmt = 4 + (sp & 3);
    sp &= ~3u;                                        /* the frame is long-aligned; the format says how much */
    sp -= 4; mem_wr(sp, retpc, 4);
    sp -= 4; mem_wr(sp, fmt << 28 | (vector & 0xFF) << 18 | (sr & 0xFFFF), 4);
    cpu.a[7] = sp;
    cpu.pc = mem_rd(cpu.vbr + vector * 4u, 4);
    cpu.t += 30;                                      /* (roughly: the vector fetch, the stacking) */
    if (cf_exc_hook) cf_exc_hook(vector, retpc, sr);
}
static void set_sr(uint32_t v)
{
    if ((v ^ cpu.sr) & 0x2000) {
        uint32_t t = cpu.a[7];
        cpu.a[7] = cpu.other_sp;
        cpu.other_sp = t;
    }
    cpu.sr = v & 0xF71F;
}

void cf_reset(uint32_t start, uint32_t sp)
{
    memset(&cpu, 0, sizeof cpu);
    cpu.sr = 0x2700;
    cpu.a[7] = sp;
    cpu.pc = start;
    
    ic_invalidate();
}

/* ---------------------------------------------------------------- the instructions */
static int illegal(uint32_t op)
{
    cpu.fault_op = op;
    cf_exception(4, cpu.fault_pc);
    return 40;
}

static int op_line0(uint32_t op)   /* bit operations, immediates */
{
    ea_t e;
    int mode = (int)(op >> 3) & 7, reg = (int)op & 7;
    if (op & 0x100 || (op & 0xF00) == 0x800) {        /* btst/bchg/bclr/bset Dn,<ea> or #imm,<ea> */
        uint32_t bit, v, type = (op >> 6) & 3, isimm = !(op & 0x100);
        int sz = mode == 0 ? 4 : 1, base;
        if (isimm) bit = ifetch16() & 0xFF; else bit = cpu.d[(op >> 9) & 7];
        bit &= sz == 4 ? 31u : 7u;
        decode_ea(&e, mode, reg, sz);
        v = ea_rd(&e, sz);
        cpu.sr = (cpu.sr & ~CC_Z) | ((v >> bit) & 1 ? 0 : CC_Z);
        if (type == 1) v ^= 1u << bit;
        if (type == 2) v &= ~(1u << bit);
        if (type == 3) v |= 1u << bit;
        if (type) ea_wr(&e, v, sz);
        if (mode == 0) base = type == 0 && isimm ? 10 : 20;
        else base = (type == 0 ? 30 : 40) + (e.kind == 3 ? 10 : 0);
        return base;
    }
    {                                                 /* ori/andi/subi/addi/eori/cmpi .l #imm,Dn */
        uint32_t sub = (op >> 9) & 7, imm, *d = &cpu.d[reg];
        int sz = 4;
        if (((op >> 6) & 3) != 2 || mode != 0) {         /* (ColdFire: .l to Dn only) */
            if (((op >> 6) & 3) == 0) sz = 1; else if (((op >> 6) & 3) == 1) sz = 2; else return illegal(op);
            if (mode != 0) return illegal(op);
        }
        imm = sz == 4 ? ifetch32() : ifetch16();
        switch (sub) {
        case 0: { uint32_t m = szmask(sz), r = (*d | imm) & m; *d = (*d & ~m) | r; set_nz(r, sz); break; }
        case 1: { uint32_t m = szmask(sz), r = (*d & imm) & m; *d = (*d & ~m) | r; set_nz(r, sz); break; }
        case 2: { uint32_t m = szmask(sz); *d = (*d & ~m) | do_sub(*d, imm, sz, 0, 1, 0); break; }
        case 3: { uint32_t m = szmask(sz); *d = (*d & ~m) | do_add(*d, imm, sz, 0, 1, 0); break; }
        case 5: { uint32_t m = szmask(sz), r = (*d ^ imm) & m; *d = (*d & ~m) | r; set_nz(r, sz); break; }
        case 6: { uint32_t x = cpu.sr & CC_X; do_sub(*d, imm, sz, 0, 0, 0); cpu.sr = (cpu.sr & ~CC_X) | x; break; }
        default: return illegal(op);
        }
        return 10;
    }
}

static int op_move(uint32_t op)
{
    static const int SZ[4] = {0, 1, 4, 2};
    int sz = SZ[(op >> 12) & 3], smode = (int)(op >> 3) & 7, sreg = (int)op & 7;
    int dmode = (int)(op >> 6) & 7, dreg = (int)(op >> 9) & 7, base;
    ea_t s, d;
    uint32_t v;
    decode_ea(&s, smode, sreg, sz);
    v = ea_rd(&s, sz);
    if (dmode == 1) {                                 /* movea: the word sign-extended, no flags */
        cpu.a[dreg] = sz == 2 ? (uint32_t)(int32_t)(int16_t)v : v;
        return s.kind == 2 ? (sz == 4 ? 20 : 30) : s.kind == 3 ? (sz == 4 ? 30 : 40) : 10;
    }
    decode_ea(&d, dmode, dreg, sz);
    ea_wr(&d, v, sz);
    set_nz(v, sz);
    if (s.kind == 1 && d.kind >= 2) base = sz == 4 ? 20 : 30;
    else {
        base = 10;
        if (s.kind == 2) base += sz == 4 ? 10 : 20;
        if (s.kind == 3) base += sz == 4 ? 20 : 30;
        if (d.kind == 3) base += 10;
    }
    return base;
}

static int op_line4(uint32_t op, uint64_t t0)
{
    int mode = (int)(op >> 3) & 7, reg = (int)op & 7;
    ea_t e;
    (void)t0;
    switch (op) {
    case 0x4E71: return 30;                            /* nop */
    case 0x4E75: cpu.pc = mem_rd(cpu.a[7], 4); cpu.a[7] += 4;  return 50;   /* rts */
    case 0x4E73: {                                    /* rte */
        uint32_t f, npc;
        if (!(cpu.sr & 0x2000)) return illegal(op);
        f = mem_rd(cpu.a[7], 4);
        npc = mem_rd(cpu.a[7] + 4, 4);
        cpu.a[7] += 8 + ((f >> 28) & 3);
        set_sr(f & 0xFFFF);
        cpu.pc = npc;
        
        return 100;
    }
    case 0x4E72: {                                    /* stop #imm */
        uint32_t v = ifetch16();
        if (!(cpu.sr & 0x2000)) return illegal(op);
        set_sr(v);
        cpu.stopped = 1;
        return 30;
    }
    case 0x4AFC: return illegal(op);                  /* illegal */
    case 0x4AC8: return 10;                           /* halt (debug): ignored */
    case 0x4ACC: return 10;                           /* pulse */
    case 0x4E7B: {                                    /* movec Rn,Rc */
        uint32_t ext = ifetch16(), v = rreg((int)(ext >> 12) & 15), rc = ext & 0xFFF;
        if (!(cpu.sr & 0x2000)) return illegal(op);
        switch (rc) {
        case 0x002: cpu.cacr = v; if (v & 0x01000000u) ic_invalidate(); break;
        case 0x801: cpu.vbr = v & ~0xFFFFFu ? v : v; break;
        case 0xC04: cpu.rambar0 = v; break;
        case 0xC05: cpu.rambar1 = v; break;
        case 0xC0F: cpu.mbar = v; break;
        case 0xC0E: cpu.mbar2 = v; break;
        default: break;
        }
        return 90;
    }
    }
    if ((op & 0xFFF0) == 0x4E40) {                    /* trap #n */
        cf_exception(32 + (op & 15), pc);
        return 150;
    }
    if ((op & 0xFFF8) == 0x4E50) {                    /* link.w An,#d */
        int32_t d16 = (int16_t)ifetch16();
        cpu.a[7] -= 4;
        mem_wr(cpu.a[7], cpu.a[reg], 4);
        cpu.a[reg] = cpu.a[7];
        cpu.a[7] += (uint32_t)d16;
        return 20;
    }
    if ((op & 0xFFF8) == 0x4E58) {                    /* unlk An */
        cpu.a[7] = cpu.a[reg];
        cpu.a[reg] = mem_rd(cpu.a[7], 4);
        cpu.a[7] += 4;
        return 20;
    }
    if ((op & 0xFFF0) == 0x4E60) {                    /* move An,USP / USP,An */
        if (!(cpu.sr & 0x2000)) return illegal(op);
        if (op & 8) cpu.a[reg] = cpu.other_sp; else cpu.other_sp = cpu.a[reg];
        return 10;
    }
    if ((op & 0xFFC0) == 0x4E80 || (op & 0xFFC0) == 0x4EC0) {   /* jsr / jmp */
        decode_ea(&e, mode, reg, 4);
        if (op & 0x40) {
            cpu.pc = e.addr;
            
            return e.kind == 3 ? 40 : 30;
        }
        cpu.a[7] -= 4;
        mem_wr(cpu.a[7], pc, 4);
        cpu.pc = e.addr;
        
        return e.kind == 3 ? 40 : 30;
    }
    if ((op & 0xFFC0) == 0x4840 && mode != 0) {        /* pea */
        decode_ea(&e, mode, reg, 4);
        cpu.a[7] -= 4;
        mem_wr(cpu.a[7], e.addr, 4);
        return e.kind == 3 ? 30 : 20;
    }
    if ((op & 0xFFF8) == 0x4840) {                    /* swap */
        uint32_t v = cpu.d[reg];
        v = v << 16 | v >> 16;
        cpu.d[reg] = v;
        set_nz(v, 4);
        return 10;
    }
    if ((op & 0xF1C0) == 0x41C0 && mode >= 2) {       /* lea (0x49C0 + Dn: extb.l) */
        decode_ea(&e, mode, reg, 4);
        cpu.a[(op >> 9) & 7] = e.addr;
        return e.kind == 3 ? 20 : 10;
    }
    if ((op & 0xFFF8) == 0x4880) { uint32_t v = (uint32_t)(int32_t)(int8_t)cpu.d[reg]; cpu.d[reg] = (cpu.d[reg] & 0xFFFF0000u) | (v & 0xFFFF); set_nz(v, 2); return 10; }   /* ext.w */
    if ((op & 0xFFF8) == 0x48C0) { uint32_t v = (uint32_t)(int32_t)(int16_t)cpu.d[reg]; cpu.d[reg] = v; set_nz(v, 4); return 10; }   /* ext.l */
    if ((op & 0xFFF8) == 0x49C0) { uint32_t v = (uint32_t)(int32_t)(int8_t)cpu.d[reg]; cpu.d[reg] = v; set_nz(v, 4); return 10; }    /* extb.l */
    if ((op & 0xFB80) == 0x4880) {                    /* movem.l */
        uint32_t mask = ifetch16(), a, i, n = 0, cnt = (uint32_t)__builtin_popcount(mask);
        decode_ea(&e, mode, reg, 4);
        a = e.addr;
        for (i = 0; i < 16; i++)
            if (mask & (1u << i)) {
                if (op & 0x400) { uint32_t v, ln = a & ~15u; movem_burst = (a & 15) && ln >= e.addr && ln + 16 <= e.addr + 4 * cnt; v = mem_rd(a, 4);   /* a whole line inside the movem bursts */ if (i < 8) cpu.d[i] = v; else cpu.a[i - 8] = v; }
                else { uint32_t ln = a & ~15u; movem_burst = (a & 15) && ln >= e.addr && ln + 16 <= e.addr + 4 * cnt; mem_wr(a, rreg((int)i), 4); }
                a += 4, n++;
            }
        movem_burst = 0;
        if (cf_mis && e.addr < SDRAM_SIZE && cnt >= 4)     /* SDRAM movem: the bursts its start's place in a line lost */
            cf_mis(cpu.fault_pc, e.addr, 16 + (int)cnt, !(op & 0x400), 0, cf_movem_lost(e.addr, cnt) *
                   (uint32_t)(op & 0x400 ? cf_t.sdram_rd_l - cf_t.sdram_burst : cf_t.sdram_wr - cf_t.sdram_wr_burst));
        return 10 + 10 * (int)n;
    }
    if ((op & 0xFF00) == 0x4200 && ((op >> 6) & 3) != 3) {   /* clr */
        int sz = ((op >> 6) & 3) == 0 ? 1 : ((op >> 6) & 3) == 1 ? 2 : 4;
        decode_ea(&e, mode, reg, sz);
        ea_wr(&e, 0, sz);
        cpu.sr = (cpu.sr & ~(CC_N | CC_V | CC_C)) | CC_Z;
        return e.kind == 3 ? 20 : 10;
    }
    if ((op & 0xFF00) == 0x4A00 && ((op >> 6) & 3) != 3) {   /* tst */
        int sz = ((op >> 6) & 3) == 0 ? 1 : ((op >> 6) & 3) == 1 ? 2 : 4;
        uint32_t v;
        decode_ea(&e, mode, reg, sz);
        v = ea_rd(&e, sz);
        set_nz(v, sz);
        if (e.kind <= 1) return 10;
        return (sz == 4 ? 20 : 30) + (e.kind == 3 ? 10 : 0);
    }
    if ((op & 0xFFF8) == 0x4080) { cpu.d[reg] = do_sub(0, cpu.d[reg], 4, cpu.sr & CC_X ? 1 : 0, 1, 1); return 10; }   /* negx.l */
    if ((op & 0xFFF8) == 0x4480) { cpu.d[reg] = do_sub(0, cpu.d[reg], 4, 0, 1, 0); return 10; }                        /* neg.l */
    if ((op & 0xFFF8) == 0x4680) { cpu.d[reg] = ~cpu.d[reg]; set_nz(cpu.d[reg], 4); return 10; }                       /* not.l */
    if ((op & 0xFFF8) == 0x40C0) { cpu.d[reg] = (cpu.d[reg] & 0xFFFF0000u) | (cpu.sr & 0xFFFF); return 10; }          /* move sr,Dn */
    if ((op & 0xFFF8) == 0x42C0) { cpu.d[reg] = (cpu.d[reg] & 0xFFFF0000u) | (cpu.sr & 0x1F); return 10; }            /* move ccr,Dn */
    if ((op & 0xFFC0) == 0x44C0) {                    /* move <ea>,ccr */
        decode_ea(&e, mode, reg, 2);
        cpu.sr = (cpu.sr & ~0x1Fu) | (ea_rd(&e, 2) & 0x1F);
        return 10;
    }
    if ((op & 0xFFC0) == 0x46C0) {                    /* move <ea>,sr */
        uint32_t v;
        if (!(cpu.sr & 0x2000)) return illegal(op);
        decode_ea(&e, mode, reg, 2);
        v = ea_rd(&e, 2);
        set_sr(v);
        return 70;
    }
    if ((op & 0xFFC0) == 0x4C00) {                    /* mulu.l / muls.l */
        uint32_t ext = ifetch16(), dl = (ext >> 12) & 7, s, r;
        decode_ea(&e, mode, reg, 4);
        s = ea_rd(&e, 4);
        if (ext & 0x400) return illegal(op);        /* (64-bit results: not on ColdFire) */
        r = (ext & 0x800) ? (uint32_t)((int32_t)cpu.d[dl] * (int64_t)(int32_t)s) : cpu.d[dl] * s;
        cpu.d[dl] = r;
        set_nz(r, 4);
        return cf_t.mul_l + (e.kind >= 2 ? 20 : 0);
    }
    if ((op & 0xFFC0) == 0x4C40) {                    /* divu.l / divs.l / remu.l / rems.l */
        uint32_t ext = ifetch16(), dq = (ext >> 12) & 7, dr = ext & 7, s, x = cpu.d[dq], q, rm;
        int sg = (ext & 0x800) != 0;
        decode_ea(&e, mode, reg, 4);
        s = ea_rd(&e, 4);
        if (!s) { cf_exception(5, cpu.fault_pc); return cf_t.div_l; }
        if (sg) {
            int32_t a = (int32_t)x, b = (int32_t)s;
            if (a == INT32_MIN && b == -1) {          /* overflow: the destination unaffected (CFPRM) */
                cpu.sr = (cpu.sr & ~(CC_N | CC_Z | CC_C)) | CC_V;
                return cf_t.div_l + (e.kind >= 2 ? 30 : 0);
            }
            q = (uint32_t)(a / b), rm = (uint32_t)(a % b);
        } else q = x / s, rm = x % s;
        if (dr == dq) { cpu.d[dq] = q; set_nz(q, 4); }
        else { cpu.d[dr] = rm; set_nz(q, 4); }
        return cf_t.div_l + (e.kind >= 2 ? 30 : 0);
    }
    if ((op & 0xFFC0) == 0x4AC0) {                    /* tas.b */
        uint32_t v;
        decode_ea(&e, mode, reg, 1);
        v = ea_rd(&e, 1);
        set_nz(v, 1);
        ea_wr(&e, v | 0x80, 1);
        return 40;
    }
    if ((op & 0xFFF8) == 0x4CC8 || op == 0x4FC8) return illegal(op);
    return illegal(op);
}

static int op_line5(uint32_t op)
{
    int mode = (int)(op >> 3) & 7, reg = (int)op & 7;
    ea_t e;
    if ((op & 0xC0) == 0xC0) {
        if ((op & 0xFFF8) == 0x51F8) {                 /* tpf (trapf), .w / .l: skips its words */
            if ((op & 7) == 2) ifetch16();
            else if ((op & 7) == 3) ifetch32();
            return 10;
        }
        if (mode != 0) return illegal(op);           /* scc Dn */
        cpu.d[reg] = (cpu.d[reg] & ~0xFFu) | (cond((int)(op >> 8) & 15) ? 0xFFu : 0u);
        return 10;
    }
    {                                                 /* addq / subq */
        uint32_t q = (op >> 9) & 7, v;
        int sz = ((op >> 6) & 3) == 0 ? 1 : ((op >> 6) & 3) == 1 ? 2 : 4;
        if (!q) q = 8;
        decode_ea(&e, mode, reg, sz);
        if (mode == 1) {                              /* to An: no flags, whole register */
            cpu.a[reg] += (op & 0x100) ? (uint32_t)-(int32_t)q : q;
            return 10;
        }
        v = ea_rd(&e, sz);
        v = (op & 0x100) ? do_sub(v, q, sz, 0, 1, 0) : do_add(v, q, sz, 0, 1, 0);
        ea_wr(&e, v, sz);
        return e.kind == 0 ? 10 : e.kind == 3 ? 40 : 30;
    }
}

static int op_branch(uint32_t op)
{
    uint32_t base = pc, c = (op >> 8) & 15, t;
    int32_t disp = (int8_t)(op & 0xFF);
    if (disp == 0) disp = (int16_t)ifetch16();
    else if (disp == -1) disp = (int32_t)ifetch32();
    t = base + (uint32_t)disp;
    if (c == 1) {                                     /* bsr */
        cpu.a[7] -= 4;
        mem_wr(cpu.a[7], pc, 4);
        cpu.pc = t;
        
        return 30;
    }
    if (c == 0) { cpu.pc = t;  return 20; }   /* bra */
    if (cond((int)c)) {
        cpu.pc = t;
        
        return disp < 0 ? 20 : 30;
    }
    return disp < 0 ? 30 : 10;
}

/* lines 8 9 B C D: or/sub/cmp/eor/and/add, the word multiplies and divides */
static int op_alu(uint32_t op)
{
    uint32_t line = op >> 12, rx = (op >> 9) & 7, opm = (op >> 6) & 7;
    int mode = (int)(op >> 3) & 7, reg = (int)op & 7;
    int sz = (opm & 3) == 0 ? 1 : (opm & 3) == 1 ? 2 : 4;
    ea_t e;
    uint32_t s, d, r;
    if (line == 8 && (opm == 3 || opm == 7)) {        /* divu.w / divs.w */
        uint32_t x = cpu.d[rx];
        decode_ea(&e, mode, reg, 2);
        s = ea_rd(&e, 2);
        if (!(s & 0xFFFF)) { cf_exception(5, cpu.fault_pc); return cf_t.div_w; }
        if (opm == 3) {
            uint32_t q = x / (s & 0xFFFF), rm = x % (s & 0xFFFF);
            if (q > 0xFFFF) cpu.sr = (cpu.sr & ~(CC_N | CC_Z | CC_C)) | CC_V;   /* overflow: N Z cleared (CFPRM) */
            else { cpu.d[rx] = rm << 16 | q; set_nz(q, 2); }
        } else {
            int32_t a = (int32_t)x, b = (int16_t)s, q, rm;
            if (a == INT32_MIN && b == -1) { cpu.sr = (cpu.sr & ~(CC_N | CC_Z | CC_C)) | CC_V; return cf_t.div_w; }
            q = a / b, rm = a % b;
            if (q > 32767 || q < -32768) cpu.sr = (cpu.sr & ~(CC_N | CC_Z | CC_C)) | CC_V;
            else { cpu.d[rx] = (uint32_t)rm << 16 | ((uint32_t)q & 0xFFFF); set_nz((uint32_t)q, 2); }
        }
        return cf_t.div_w + (e.kind >= 2 ? 30 : 0);
    }
    if (line == 0xC && (opm == 3 || opm == 7)) {      /* mulu.w / muls.w */
        decode_ea(&e, mode, reg, 2);
        s = ea_rd(&e, 2);
        if (opm == 3) r = (cpu.d[rx] & 0xFFFF) * (s & 0xFFFF);
        else r = (uint32_t)((int32_t)(int16_t)cpu.d[rx] * (int32_t)(int16_t)s);
        cpu.d[rx] = r;
        set_nz(r, 4);
        return cf_t.mul_w + (e.kind == 2 ? 20 : e.kind == 3 ? 80 : e.kind == 1 ? 50 : 0);
    }
    if ((line == 9 || line == 0xD || line == 0xB) && (opm == 3 || opm == 7)) {   /* suba / adda / cmpa */
        int asz = opm == 3 ? 2 : 4;
        decode_ea(&e, mode, reg, asz);
        s = ea_rd(&e, asz);
        if (asz == 2) s = (uint32_t)(int32_t)(int16_t)s;
        if (line == 9) cpu.a[rx] -= s;
        else if (line == 0xD) cpu.a[rx] += s;
        else { uint32_t x = cpu.sr & CC_X; do_sub(cpu.a[rx], s, 4, 0, 0, 0); cpu.sr = (cpu.sr & ~CC_X) | x; }
        return e.kind <= 1 ? 10 : e.kind == 3 ? 40 : 30;
    }
    if ((line == 9 || line == 0xD) && (opm & 4) && (mode == 0 || mode == 1)) {   /* subx / addx (Dy,Dx) */
        if (mode == 1) return illegal(op);
        if (line == 9) cpu.d[rx] = do_sub(cpu.d[rx], cpu.d[reg], 4, cpu.sr & CC_X ? 1 : 0, 1, 1);
        else cpu.d[rx] = do_add(cpu.d[rx], cpu.d[reg], 4, cpu.sr & CC_X ? 1 : 0, 1, 1);
        return 10;
    }
    if (line == 0xB && (opm & 4)) {                   /* eor Dx,<ea> (cmpm is not ColdFire) */
        decode_ea(&e, mode, reg, sz);
        d = ea_rd(&e, sz);
        r = d ^ cpu.d[rx];
        ea_wr(&e, r, sz);
        set_nz(r, sz);
        return e.kind == 0 ? 10 : e.kind == 3 ? 40 : 30;
    }
    decode_ea(&e, mode, reg, sz);
    if (!(opm & 4) || line == 0xB) {                  /* <ea>,Dx */
        uint32_t m = szmask(sz);
        s = ea_rd(&e, sz);
        d = cpu.d[rx];
        switch (line) {
        case 8: r = (d | s) & m; set_nz(r, sz); break;
        case 0xC: r = (d & s) & m; set_nz(r, sz); break;
        case 9: r = do_sub(d, s, sz, 0, 1, 0); break;
        case 0xD: r = do_add(d, s, sz, 0, 1, 0); break;
        default: { uint32_t x = cpu.sr & CC_X; do_sub(d, s, sz, 0, 0, 0); cpu.sr = (cpu.sr & ~CC_X) | x; r = d; break; }
        }
        if (line != 0xB) cpu.d[rx] = (d & ~m) | (r & m);
        return e.kind <= 1 ? 10 : e.kind == 3 ? 40 : 30;
    }
    s = cpu.d[rx];                                    /* Dx,<ea> */
    d = ea_rd(&e, sz);
    switch (line) {
    case 8: r = d | s; set_nz(r, sz); break;
    case 0xC: r = d & s; set_nz(r, sz); break;
    case 9: r = do_sub(d, s, sz, 0, 1, 0); break;
    default: r = do_add(d, s, sz, 0, 1, 0); break;
    }
    ea_wr(&e, r, sz);
    return e.kind == 0 ? 10 : e.kind == 3 ? 40 : 30;
}

static int op_shift(uint32_t op)
{
    uint32_t dx = op & 7, cnt = (op >> 9) & 7, v = cpu.d[dx], c = 0, r;
    int left = (op >> 8) & 1, type = (op >> 3) & 3;
    if (((op >> 6) & 3) != 2) return illegal(op);     /* (.l only on ColdFire) */
    if (op & 0x20) cnt = cpu.d[cnt] & 63;             /* count in a register, modulo 64 */
    else if (!cnt) cnt = 8;
    if (type != 0 && type != 1) return illegal(op);   /* (no rotates on ColdFire) */
    if (!cnt) {
        set_nz(v, 4);
        return 10;
    }
    if (left) {
        r = cnt >= 32 ? 0 : v << cnt;
        c = cnt > 32 ? 0 : (v >> (32 - cnt)) & 1;
    } else if (type == 0) {                           /* asr */
        r = cnt >= 32 ? (uint32_t)((int32_t)v >> 31) : (uint32_t)((int32_t)v >> cnt);
        c = cnt >= 32 ? v >> 31 : (v >> (cnt - 1)) & 1;
    } else {                                          /* lsr */
        r = cnt >= 32 ? 0 : v >> cnt;
        c = cnt > 32 ? 0 : (v >> (cnt - 1)) & 1;
    }
    cpu.d[dx] = r;
    set_nz(r, 4);                                     /* V always cleared (CFPRM: ASL too) */
    cpu.sr = (cpu.sr & ~(CC_C | CC_X)) | (c ? CC_C | CC_X : 0);
    return 10;
}

int cf_step(void)
{
    uint32_t op, at;
    uint64_t t0;
    int base;
    if (cpu.halted) return 0;
    /* an interrupt: above the mask, or level 7 */
    if (cpu.ipl_pending && (cpu.ipl_pending > ((cpu.sr >> 8) & 7) || cpu.ipl_pending == 7)) {
        uint32_t lvl = cpu.ipl_pending, vec = cpu.ipl_vector ? cpu.ipl_vector : 24 + lvl;
        cpu.stopped = 0;
        cpu.fault_pc = cpu.pc;
        cf_exception(vec, cpu.pc);
        cpu.t += 120;                                /* (as a trap's 15 cycles, with cf_exception's 3) */
        cpu.sr = (cpu.sr & ~0x700u) | lvl << 8;
        cpu.ipl_pending = 0;                         /* (sys.c asserts it again while the source is pending) */
        return 1;
    }
    if (cpu.stopped) { cpu.t += 10; return 1; }
    at = pc = cpu.pc;
    if (at == cf_stop_pc) { cpu.halted = 1; return 0; }
    cpu.fault_pc = at;
    t0 = cpu.t;
    stored = 0;
    kbus_t = 0;
    if (cf_t.ifp) ifp_begin(at), cpu.t += if_stall;
    op = ifetch16();
    cpu.pc = 0xFFFFFFFFu;                             /* (set when the instruction branches) */
    switch (op >> 12) {
    case 0: base = op_line0(op); break;
    case 1: case 2: case 3: base = op_move(op); break;
    case 4: base = op_line4(op, t0); break;
    case 5: base = op_line5(op); break;
    case 6: base = op_branch(op); break;
    case 7:
        if (op & 0x100) { base = illegal(op); break; }   /* (mvs / mvz: ISA_B) */
        cpu.d[(op >> 9) & 7] = (uint32_t)(int32_t)(int8_t)op;
        set_nz(cpu.d[(op >> 9) & 7], 4);
        base = 10;
        break;
    case 8: case 9: case 0xB: case 0xC: case 0xD: base = op_alu(op); break;
    case 0xA: base = op_emac(op, t0); break;
    case 0xE: base = op_shift(op); break;
    case 0xF:
        if ((op & 0xFF20) == 0xF420) { cpu.t += 0; ic_invalidate(); base = 110; break; }   /* cpushl / cpusha */
        if ((op & 0xFFC0) == 0xFBC0) { ifetch16(); base = 50; break; }   /* wdebug */
        base = illegal(op);
        break;
    default: base = illegal(op); break;
    }
    if (cpu.pc == 0xFFFFFFFFu) cpu.pc = pc;
    /* the base time (the UM's zero-wait figure) after whatever the memory and the EMAC added */
    cpu.t += (uint64_t)base;
    if (cf_t.ifp) {                                   /* the IFP fetches ahead in the cycles the operands left it */
        uint64_t e = cpu.t - t0 - if_stall;
        oep_pos = pc & ~3u;
        next_seq = pc;
        ic.fetch_stall += if_stall;
        ifp_run(cf_t.kbus ? (e > kbus_t ? e - kbus_t : 0) : e);
    }
    if (stored) cpu.store_free = cpu.t + (uint64_t)cf_t.store_stall;
    cpu.insns++;
    cf_ifstall = (uint32_t)if_stall;
    if (cf_prof) cf_prof(at, (uint32_t)(cpu.t - t0));
    return cpu.halted ? 0 : 1;
}
