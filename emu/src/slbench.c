/* SPDX-License-Identifier: MIT
 * emu/slbench: SLOOP's render on the cycle-timed MCF5249 model, from the firmware's own linked ELF (sloop/build/
 * sl.elf: every function and object at its address on the unit, the SRAM sections where start.S puts them, the
 * engines' code copied into the arenas by the firmware itself). The harness calls the firmware's API as ui/app.c
 * does: sl_init (which runs the boot's EMAC checks and the timing probe: its "slk:" line), sl_samples_set,
 * sl_select, sl_sound_load, sl_key, sl_poll, then sl_render + sl_post a block of 32 frames at a time, and reads
 * the firmware's own engine profile (sl_eprof: the CPU log's "eng NAME vb cN", from TIMER0, modelled as the chip's:
 * the bus / 8 = 16 core cycles a tick).
 *
 *   slbench [options] "SOUND NAME" [more sounds, one part each: T1 T2 T3]
 *     -e ELF        (default emu/ref/sl.elf)        -s SAMPLES.BIN   (default sloop/build/gen/SAMPLES.BIN)
 *     -n N          keys held on each part (default 3: C4 E4 G4 ...)
 *     -w W -b B     warm-up blocks, measured blocks (default 300, 300)
 *     -r R          let the keys go every R blocks and press them again the next (note-ons in the measure)
 *     -P L          I-cache lines evicted between blocks (the other tasks and the interrupts; README.md)
 *     -f N          the N functions that took most cycles      -W out.wav  the render (22 050 Hz)
 *     -T name=val   a timing parameter (tenths of a cycle; cf.h)   -l  list the sounds   -q quiet
 *     -D N          the SDRAM data accesses of the measured blocks: by function (reads, writes, cycles) and the N
 *                   costliest sites (instruction, the object it reads or writes). Code the firmware copied into an
 *                   engine arena (engines.c eng_code) is named after its function in the image (PORTING.md rule 24)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "elf.h"

#define RET_MAGIC 0x00000400u   /* the harness' return address (SDRAM, never code on the unit: the low pool) */
#define EXC_MAGIC 0x00000800u   /* every exception vector points here: a fault stops the run */
#define VECTORS   0x00001000u
#define SCRATCH   0x00300000u   /* harness scratch (the sample pool region, unused by the image) */
#define SAMPLES   0x00100000u

static uint32_t stack_top;
static uint64_t io_unknown;
static uint32_t io_rd(uint32_t a, int s)
{
    if (a == MBAR_BASE + 0x14C) return (uint32_t)(cpu.t / 160u) & 0xFFFFu;   /* TCN0: bus / 8 = core / 16 */
    if (a == MBAR_BASE + 0x18C) return (uint32_t)((cpu.t / 1400u) % 1000u * 279u / 1000u);   /* TCN1: the 1 ms tick */
    (void)s;
    io_unknown++;
    return 0;
}
static void io_wr(uint32_t a, uint32_t v, int s) { (void)a, (void)v, (void)s; }

/* the kernel's audio interrupts, at their rates (drum_machine/kernel/src/audio.c): the effect send's IIS2 TX FIFO
 * empty (11 025 a second, level 6, vector 67) and the DMA out / in blocks of 128 frames (344.5 a second, levels 7 /
 * 6, autovectors 31 / 30). On the unit they land in the render and are in its time (-I 0: none) */
static int irq_on = 1;
static uint64_t next_send, next_dma;
static uint32_t tick_var;
static void irq_poll(void)
{
    if (!irq_on || cpu.ipl_pending) return;
    if (cpu.t >= next_dma) {
        next_dma += 4063492u;                         /* 140e6 / 344.53 cycles, tenths */
        cpu.ipl_pending = 7, cpu.ipl_vector = 31;
    } else if (cpu.t >= next_send) {
        next_send += 126984u;                         /* 140e6 / 11025 */
        if (((cpu.sr >> 8) & 7) < 6) cpu.ipl_pending = 6, cpu.ipl_vector = 67;
    }
}

/* call a firmware function: arguments pushed right to left, a return to RET_MAGIC */
static uint32_t call(uint32_t fn, int n, const uint32_t *args)
{
    int i;
    uint64_t guard = cpu.insns + 400000000ull;
    cpu.a[7] = stack_top;
    for (i = n - 1; i >= 0; i--) { cpu.a[7] -= 4; mem_poke(cpu.a[7], args[i], 4); }
    cpu.a[7] -= 4;
    mem_poke(cpu.a[7], RET_MAGIC, 4);
    cpu.pc = fn;
    cpu.halted = 0;
    cf_stop_pc = RET_MAGIC;
    static uint32_t ring[64];
    static unsigned rp;
    static uint32_t brk = 1;
    static int nbrk;
    if (brk == 1) brk = getenv("EMU_BREAK") ? (uint32_t)strtoul(getenv("EMU_BREAK"), 0, 16) : 0;
    if (tick_var) mem_poke(tick_var, (uint32_t)(cpu.t / 1400000u), 4);   /* FreeRTOS xTickCount: ms */
    while (cf_step()) {
        ring[rp++ & 63] = cpu.fault_pc;
        if (irq_on) irq_poll();
        if (cpu.pc == brk && nbrk++ < 6) {
            int j;
            fprintf(stderr, "break %08x:", (unsigned)brk);
            for (j = 0; j < 8; j++) fprintf(stderr, " d%d=%08x", j, (unsigned)cpu.d[j]);
            for (j = 0; j < 8; j++) fprintf(stderr, " a%d=%08x", j, (unsigned)cpu.a[j]);
            fprintf(stderr, " sr=%04x\n", (unsigned)cpu.sr);
        }
        if (cpu.pc < 0x600000u && cpu.pc != RET_MAGIC && cpu.pc != EXC_MAGIC && cpu.pc < VECTORS) {
            unsigned j;
            fprintf(stderr, "emu: jumped to %08x; the last instructions:\n", (unsigned)cpu.pc);
            for (j = 0; j < 64; j++) {
                uint32_t q = ring[(rp + j) & 63];
                fprintf(stderr, "  %08x %04x %s\n", (unsigned)q, (unsigned)mem_peek(q, 2), sym_func_name(sym_func_at(q)));
            }
            exit(3);
        }
        if (cpu.pc == EXC_MAGIC) {
            uint32_t f = mem_peek(cpu.a[7], 4);
            fprintf(stderr, "emu: exception %u at %08x (op %04x) in %s, called from %08x\n", (unsigned)((f >> 18) & 0xFF),
                    (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op, sym_func_name(sym_func_at(cpu.fault_pc)),
                    (unsigned)mem_peek(cpu.a[7] + 8, 4));
            exit(3);
        }
        if (cpu.insns > guard) { fprintf(stderr, "emu: no return from %08x\n", (unsigned)fn); exit(3); }
    }
    if (cpu.halted != 1) {
        fprintf(stderr, "emu: stopped (%u) at %08x op %04x, in %s\n", (unsigned)cpu.halted, (unsigned)cpu.fault_pc,
                (unsigned)cpu.fault_op, sym_func_name(sym_func_at(cpu.fault_pc)));
        exit(3);
    }
    cpu.halted = 0;
    return cpu.d[0];
}
static uint32_t call0(const char *f) { return call(sym_addr(f), 0, 0); }
static uint32_t call1(const char *f, uint32_t a) { return call(sym_addr(f), 1, &a); }
static uint32_t call2(const char *f, uint32_t a, uint32_t b) { uint32_t v[2] = {a, b}; return call(sym_addr(f), 2, v); }
static uint32_t call3(const char *f, uint32_t a, uint32_t b, uint32_t c) { uint32_t v[3] = {a, b, c}; return call(sym_addr(f), 3, v); }
static uint32_t call4(const char *f, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { uint32_t v[4] = {a, b, c, d}; return call(sym_addr(f), 4, v); }
static void str_at(uint32_t a, char *b, int n)
{
    int i;
    for (i = 0; i < n - 1; i++) if (!(b[i] = (char)mem_peek(a + (uint32_t)i, 1))) break;
    b[i] = 0;
}

/* the profile: cycles by function */
static uint64_t *fcyc, *fins, *ffetch;
static uint8_t *fsram;   /* the function ran from SRAM (its own place, or a copy in an arena) */
static int prof_on;
static int trace_calls;
/* -H: the hottest instructions (by address; SRAM and the image) */
#define HOT_N (1u << 20)
static uint32_t *hot_cyc, *hot_cnt;
static int hot_idx(uint32_t pc)
{
    if (pc >= 0x600000u && pc < 0x700000u) return (int)((pc - 0x600000u) >> 1);
    if (pc >= SRAM0_BASE && pc < SRAM0_BASE + 0x20000u) return (int)(0x80000u + ((pc - SRAM0_BASE) >> 1));
    return -1;
}
/* -D: the SDRAM data accesses, by (instruction, object) */
#define SD_N (1u << 16)
typedef struct { uint32_t pc, obj, n, rd; uint64_t cyc; } sd_site_t;
static sd_site_t *sd_tab;
static int sd_on;
static const sym_t **dsyms;                          /* the data objects, by address */
static int ndsyms;
static int dsym_cmp(const void *x, const void *y)
{
    uint32_t a = (*(const sym_t *const *)x)->addr, b = (*(const sym_t *const *)y)->addr;
    return a < b ? -1 : a > b;
}
static void dsym_init(void)
{
    int i;
    dsyms = malloc(sizeof *dsyms * (size_t)nsyms);
    for (i = 0; i < nsyms; i++)
        if (!syms[i].func && syms[i].size) dsyms[ndsyms++] = &syms[i];
    qsort(dsyms, (size_t)ndsyms, sizeof *dsyms, dsym_cmp);
}
#define OBJ_SAMPLES 0xFFFFFFFEu
static uint32_t obj_at(uint32_t a)                   /* index in dsyms, OBJ_SAMPLES, or 0x80000000 | the 4 KB page */
{
    int lo = 0, hi = ndsyms - 1, m;
    if (a >= SAMPLES && a < SAMPLES + 0x180000u) return OBJ_SAMPLES;
    if (ndsyms && a >= dsyms[0]->addr) {
        while (lo < hi) {
            m = (lo + hi + 1) / 2;
            if (dsyms[m]->addr <= a) lo = m; else hi = m - 1;
        }
        if (a < dsyms[lo]->addr + dsyms[lo]->size) return (uint32_t)lo;
    }
    return 0x80000000u | (a >> 12);
}
static void obj_name(uint32_t o, char *b, size_t n)
{
    if (o == OBJ_SAMPLES) snprintf(b, n, "SAMPLES.BIN");
    else if (o & 0x80000000u) snprintf(b, n, "?%05x000", (unsigned)(o & 0xFFFFFu));
    else snprintf(b, n, "%s", dsyms[o]->name);
}
static void sd_hook(uint32_t pc, uint32_t a, int sz, int wr, uint32_t cyc)
{
    uint32_t o, h, k;
    (void)sz;
    if (!sd_on) return;
    o = obj_at(a);
    h = (pc * 2654435761u ^ o * 40503u) & (SD_N - 1u);
    for (k = 0; k < SD_N; k++, h = (h + 1u) & (SD_N - 1u)) {
        sd_site_t *e = &sd_tab[h];
        if (!e->n) e->pc = pc, e->obj = o;
        if (e->pc == pc && e->obj == o) {
            e->n++, e->rd += !wr, e->cyc += cyc;
            return;
        }
    }
}
/* the function a pc is in: the image's, or for a copy in an engine arena (eng_code_hdr_t at the arena's end: n, low,
 * fn[4], at[4]) the original's, at the same offset */
static uint32_t code_orig(uint32_t pc)
{
    static const char *const AR[3] = {"eng_arena0", "eng_arena1", "eng_arena2"};
    int p;
    uint32_t i;
    for (p = 0; p < 3; p++) {
        const sym_t *s = sym_find(AR[p]);
        uint32_t h, n, end;
        if (!s || pc < s->addr || pc >= s->addr + s->size) continue;
        h = s->addr + s->size - 40u, n = mem_peek(h, 4), end = h;
        for (i = 0; i < n && i < 4; i++) {
            uint32_t fn = mem_peek(h + 8u + 4u * i, 4), at = mem_peek(h + 24u + 4u * i, 4);
            if (pc >= at && pc < end) return fn + (pc - at);
            end = at;
        }
    }
    return pc;
}
static void sd_report(int top, int blocks)
{
    int nf = sym_nfuncs(), i, j;
    uint64_t *fr = calloc((size_t)nf + 1, 8), *fw = calloc((size_t)nf + 1, 8), *fc = calloc((size_t)nf + 1, 8), tot = 0, totn = 0;
    uint32_t k;
    char on[64];
    for (k = 0; k < SD_N; k++) {
        sd_site_t *e = &sd_tab[k];
        int f;
        if (!e->n) continue;
        e->pc = code_orig(e->pc);
        f = sym_func_at(e->pc);
        f = f < 0 ? nf : f;
        fr[f] += e->rd, fw[f] += e->n - e->rd, fc[f] += e->cyc, tot += e->cyc, totn += e->n;
    }
    printf("SDRAM data: %.0f accesses, %.0f cycles a block (%.1f %% of 203 174)\n", (double)totn / blocks,
           (double)tot / 10.0 / blocks, (double)tot / 10.0 / blocks * 100.0 / 203174.0);
    for (i = 0; i < 25; i++) {
        int best = -1;
        for (j = 0; j <= nf; j++) if (fc[j] && (best < 0 || fc[j] > fc[best])) best = j;
        if (best < 0) break;
        printf("  %8.0f cyc/blk  %7.1f rd  %6.1f wr  %s\n", (double)fc[best] / 10.0 / blocks, (double)fr[best] / blocks,
               (double)fw[best] / blocks, best < nf ? sym_func_name(best) : "?");
        fc[best] = 0;
    }
    printf("costliest sites (instruction -> object):\n");
    for (i = 0; i < top; i++) {
        uint32_t best = SD_N;
        uint64_t bv = 0;
        for (k = 0; k < SD_N; k++) if (sd_tab[k].n && !(sd_tab[k].rd & 0x80000000u) && sd_tab[k].cyc > bv) bv = sd_tab[k].cyc, best = k;
        if (best == SD_N) break;
        {
            sd_site_t *e = &sd_tab[best];
            int f = sym_func_at(e->pc);
            obj_name(e->obj, on, sizeof on);
            printf("  %8.0f cyc/blk  x%7.1f %s  %s+0x%x (%08x)  %s\n", (double)e->cyc / 10.0 / blocks, (double)e->n / blocks,
                   e->rd == e->n ? "rd" : e->rd ? "rw" : "wr", sym_func_name(f), (unsigned)(e->pc - sym_func_addr(f)),
                   (unsigned)e->pc, on);
            e->rd |= 0x80000000u;
        }
    }
    free(fr), free(fw), free(fc);
}

static void prof(uint32_t pc, uint32_t dt)
{
    if (trace_calls) {
        int f = sym_func_at(pc);
        static uint32_t lastpc;
        if (f >= 0 && sym_func_addr(f) == pc && trace_calls-- > 0) fprintf(stderr, "  -> %s (from %08x)\n", sym_func_name(f), (unsigned)lastpc);
        lastpc = pc;
    }
    static uint32_t lo = 1, hi = 0;
    static int cur = -1;
    if (!prof_on) return;
    if (pc < lo || pc >= hi) {
        uint32_t o = code_orig(pc);                  /* (a copy in an engine arena: its function's name) */
        cur = sym_func_at(o);
        lo = sym_func_addr(cur);
        hi = cur + 1 < sym_nfuncs() ? sym_func_addr(cur + 1) : 0xFFFFFFFFu;
        if (o != pc)
            hi = pc - o + hi, lo = pc - o + lo;      /* (the copy's range, as far as the function's) */
    }
    if (cur >= 0) fcyc[cur] += dt, fins[cur]++, ffetch[cur] += cf_ifstall, fsram[cur] |= pc >= 0xA0000000u;
    if (hot_cyc) {
        int h = hot_idx(pc);
        if (h >= 0) hot_cyc[h] += dt, hot_cnt[h]++;
    }
}

static void wav_hdr(FILE *f, uint32_t frames)
{
    uint32_t h[11] = {0x46464952, 36 + frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, 22050, 22050 * 4, 0x00100004,
                      0x61746164, frames * 4};
    fwrite(h, 4, 11, f);
}

int main(int argc, char **argv)
{
    const char *elf = "ref/sl.elf", *smp = "../sloop/build/gen/SAMPLES.BIN", *wav = 0;
    int sdtop = -1, hot = 0, nkeys = 3, warm = 300, blocks = 300, retrig = 0, evict = 0, top = 0, list = 0, quiet = 0, i, a;
    const char *sounds[3] = {0, 0, 0};
    int nsounds = 0;
    static const int KEYS[8] = {7, 11, 14, 18, 9, 12, 16, 19};
    uint32_t entry, lr, send, aux, ep;
    int has_aux = 0;
    FILE *wf = 0;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-e") && a + 1 < argc) elf = argv[++a];
        else if (!strcmp(argv[a], "-s") && a + 1 < argc) smp = argv[++a];
        else if (!strcmp(argv[a], "-n") && a + 1 < argc) nkeys = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-w") && a + 1 < argc) warm = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-b") && a + 1 < argc) blocks = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-r") && a + 1 < argc) retrig = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-P") && a + 1 < argc) evict = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-f") && a + 1 < argc) top = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-H") && a + 1 < argc) hot = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-D") && a + 1 < argc) sdtop = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-I") && a + 1 < argc) irq_on = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-W") && a + 1 < argc) wav = argv[++a];
        else if (!strcmp(argv[a], "-T") && a + 1 < argc) { if (!cf_timing_set(argv[++a])) { fprintf(stderr, "unknown -T %s\n", argv[a]); return 2; } }
        else if (!strcmp(argv[a], "-l")) list = 1;
        else if (!strcmp(argv[a], "-q")) quiet = 1;
        else if (argv[a][0] != '-' && nsounds < 3) sounds[nsounds++] = argv[a];
        else { fprintf(stderr, "slbench: bad argument %s (see the source's header)\n", argv[a]); return 2; }
    }
    if (elf_load(elf, &entry)) return 2;
    if (sdtop >= 0) sd_tab = calloc(SD_N, sizeof *sd_tab), dsym_init(), cf_sdram_hook = sd_hook;
    cf_io_rd = io_rd, cf_io_wr = io_wr;
    {
        const sym_t *st = sym_find("audio_stack");   /* the audio task's stack (SRAM0), as on the unit */
        stack_top = st ? st->addr + st->size : SRAM0_BASE + SRAM0_SIZE - 16;
        stack_top &= ~3u;
    }
    cf_reset(0, stack_top);
    cpu.sr = 0x2700;
    cpu.cacr = 0x80000000u;
    mem_poke(RET_MAGIC, 0x4AFC, 2);
    for (i = 0; i < 256; i++) mem_poke(VECTORS + 4u * (uint32_t)i, EXC_MAGIC, 4);
    cpu.vbr = VECTORS;
    {
        const sym_t *v;
        if ((v = sym_find("audio_send_isr"))) mem_poke(VECTORS + 67u * 4u, v->addr, 4);
        if ((v = sym_find("audio_dma_out_isr"))) mem_poke(VECTORS + 31u * 4u, v->addr, 4);
        if ((v = sym_find("audio_dma_in_isr"))) mem_poke(VECTORS + 30u * 4u, v->addr, 4);
        if ((v = sym_find("xTickCount"))) tick_var = v->addr;
    }
    fcyc = calloc((size_t)sym_nfuncs() + 1, sizeof *fcyc);
    fins = calloc((size_t)sym_nfuncs() + 1, sizeof *fins);
    ffetch = calloc((size_t)sym_nfuncs() + 1, sizeof *ffetch);
    fsram = calloc((size_t)sym_nfuncs() + 1, 1);
    if (hot) hot_cyc = calloc(HOT_N, 4), hot_cnt = calloc(HOT_N, 4);
    cf_prof = prof;

    if (getenv("EMU_TRACE")) trace_calls = atoi(getenv("EMU_TRACE"));
    if (getenv("EMU_WATCH")) cf_watch = (uint32_t)strtoul(getenv("EMU_WATCH"), 0, 16);
    call0("sl_init");                                 /* (the boot's checks and probe: slk_select) */
    if (getenv("EMU_DEBUG")) { char b[300]; str_at(0x0078e6fcu, b, 300); fprintf(stderr, "sl_init: %llu instructions, %.0f cycles; slk_status %08x st=\"%s\"\n", (unsigned long long)cpu.insns, (double)cpu.t / 10.0, (unsigned)mem_peek(sym_addr("slk_status"), 4), b); }
    {
        char b[400];
        const sym_t *s = sym_find("slk_status");
        if (s) { str_at(mem_peek(s->addr, 4), b, sizeof b); if (!quiet) printf("slk: %s\n", b); }
        if (cpu.emac_bad && !quiet) printf("(EMAC modes not modelled: %u operations)\n", (unsigned)cpu.emac_bad);
    }
    {                                                 /* the samples */
        FILE *f = fopen(smp, "rb");
        if (f) {
            size_t n = fread(mem_ptr(SAMPLES, 0x180000), 1, 0x180000, f);
            fclose(f);
            if (n) call1("sl_samples_set", SAMPLES);
            if (n && sym_find("sl_pcm_build")) {     /* GRAIN's decoded samples (ui/app.c samples_load), after them */
                uint32_t pl = call0("sl_pcm_len"), pa = 0x00400000u;   /* (the pool region, past SCRATCH) */
                if (pa + pl <= 0x005F0000u) call1("sl_pcm_build", pa);
                else fprintf(stderr, "slbench: no room for GRAIN's samples (%u bytes)\n", (unsigned)pl);
            }
        } else if (!quiet) fprintf(stderr, "slbench: no %s: SAMPLE and GRAIN silent\n", smp);
    }
    if (list) {
        int n = (int)call0("sl_sound_n");
        for (i = 0; i < n; i++) {
            char nm[40], kd[40];
            str_at(call1("sl_sound_name", (uint32_t)i), nm, sizeof nm);
            str_at(call1("sl_sound_kind", (uint32_t)i), kd, sizeof kd);
            printf("%3d %-8s %s\n", i, kd, nm);
        }
        return 0;
    }
    for (i = 0; i < nsounds; i++) {                   /* each sound on its part, T1.. */
        int n = (int)call0("sl_sound_n"), k, found = -1;
        for (k = 0; k < n && found < 0; k++) {
            char nm[40], kd[40], full[90];
            str_at(call1("sl_sound_name", (uint32_t)k), nm, sizeof nm);
            str_at(call1("sl_sound_kind", (uint32_t)k), kd, sizeof kd);
            snprintf(full, sizeof full, "%s:%s", kd, nm);
            if (!strcasecmp(sounds[i], nm) || !strcasecmp(sounds[i], full)) found = k;
        }
        if (found < 0) { fprintf(stderr, "slbench: no sound \"%s\" (-l lists them)\n", sounds[i]); return 2; }
        call1("sl_select", (uint32_t)i);
        call2("sl_sound_load", (uint32_t)i, (uint32_t)found);
        call0("sl_poll");
    }
    {
        const sym_t *fb = sym_find("fill_buf"), *sb = sym_find("sbuf");   /* the kernel's own buffers */
        lr = fb ? fb->addr : SCRATCH;
        send = sb ? sb->addr : SCRATCH + 0x1000;
        const sym_t *ax = sym_find("audio_aux");      /* (the kernel's, SRAM1) */
        aux = ax ? ax->addr : SCRATCH + 0x3000;
        has_aux = ax != 0;
    }
    ep = SCRATCH + 0x2000;
    if (wav) { wf = fopen(wav, "wb"); wav_hdr(wf, (uint32_t)(warm + blocks) * 32u); }
    {
        uint32_t t0[16], n0[16], t1[16], n1[16], ph0[5], ph1[5], k;
        uint64_t c0 = 0, worst = 0, ic0 = 0, ic1 = 0, rsum = 0;
        int blk;
        uint32_t rng = 12345;
        for (blk = 0; blk < warm + blocks; blk++) {
            uint64_t tb;
            int p;
            if (blk == warm) {
                call3("sl_eprof", ep, ep + 64, ep + 128);
                for (k = 0; k < 16; k++) t0[k] = mem_peek(ep + 4 * k, 4), n0[k] = mem_peek(ep + 64 + 4 * k, 4);
                for (k = 0; k < 5; k++) ph0[k] = mem_peek(ep + 128 + 4 * k, 4);
                c0 = cpu.t;
                ic0 = ic.misses, ic1 = ic.hits;
                memset(fcyc, 0, sizeof *fcyc * (size_t)sym_nfuncs());
                memset(fins, 0, sizeof *fins * (size_t)sym_nfuncs());
                memset(ffetch, 0, sizeof *ffetch * (size_t)sym_nfuncs());
            }
            if (blk == 2 || (retrig > 1 && blk > 2 && blk % retrig == 1))   /* the keys down */
                for (p = 0; p < (nsounds ? nsounds : 0); p++) {
                    call1("sl_select", (uint32_t)p);
                    for (k = 0; k < (uint32_t)nkeys && k < 8; k++) call2("sl_key", (uint32_t)KEYS[k], 1);
                }
            if (retrig > 1 && blk > 2 && blk % retrig == 0)
                for (p = 0; p < nsounds; p++) {
                    call1("sl_select", (uint32_t)p);
                    for (k = 0; k < (uint32_t)nkeys && k < 8; k++) call2("sl_key", (uint32_t)KEYS[k], 0);
                }
            for (k = 0; k < (uint32_t)evict; k++) {    /* the other tasks between blocks */
                rng = rng * 1664525u + 1013904223u;
                ic.valid[(rng >> 9) & 511u] = 0;
            }
            tb = cpu.t;
            prof_on = blk >= warm;
            sd_on = blk >= warm;
            cpu.sr = 0x2000;
            if (!next_send) next_send = cpu.t + 126984u, next_dma = cpu.t + 4063492u;
            if (has_aux)
                call4("sl_render", lr, send, aux, 32);   /* (kernel 1.58: aux, the chorus send, the third of the link) */
            else
                call3("sl_render", lr, send, 32);        /* (an older image: ref/sl.elf) */
            call2("sl_post", lr, 32);
            cpu.sr = 0x2700;
            prof_on = 0;
            sd_on = 0;
            if (blk >= warm) {
                rsum += cpu.t - tb;
                if (cpu.t - tb > worst) worst = cpu.t - tb;
            }
            if (wf) {
                for (k = 0; k < 64; k++) {
                    int32_t v = (int32_t)mem_peek(lr + 4 * k, 4) >> 8;
                    int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
                    fwrite(&s, 2, 1, wf);
                }
            }
        }
        prof_on = 0;
        call3("sl_eprof", ep, ep + 64, ep + 128);
        for (k = 0; k < 16; k++) t1[k] = mem_peek(ep + 4 * k, 4), n1[k] = mem_peek(ep + 64 + 4 * k, 4);
        for (k = 0; k < 5; k++) ph1[k] = mem_peek(ep + 128 + 4 * k, 4);
        {
            double per = (double)rsum / 10.0 / blocks;
            (void)c0;
            printf("render + post: %.0f cycles a block of 32 frames (%.1f %% of 203 174), worst %.0f; I-cache %.1f misses a block (%.1f %% of the lines fetched)\n",
                   per, per * 100.0 / 203174.0, (double)worst / 10.0, (double)(ic.misses - ic0) / blocks,
                   100.0 * (double)(ic.misses - ic0) / (double)((ic.misses - ic0) + (ic.hits - ic1) + 1));
        }
        for (k = 0; k < 16; k++) {
            uint32_t dn = n1[k] - n0[k], dt = t1[k] - t0[k];
            char nm[24];
            if (!dn) continue;
            str_at(call1("sl_engine_name_i", k), nm, sizeof nm);
            printf("eng %s %u c%u", nm, (unsigned)dn, (unsigned)(dt * 16u / dn));
            if (k == 10)
                printf(" phys blk%u run%u out%u hit%u miss%u", (unsigned)((ph1[0] - ph0[0]) * 16u / dn),
                       (unsigned)((ph1[1] - ph0[1]) * 16u / dn), (unsigned)((ph1[2] - ph0[2]) * 16u / dn),
                       (unsigned)(ph1[3] - ph0[3]), (unsigned)(ph1[4] - ph0[4]));
            printf("\n");
        }
        if (top) {
            int nf = sym_nfuncs(), j;
            uint64_t tot = 0;
            for (j = 0; j < nf; j++) tot += fcyc[j];
            for (i = 0; i < top; i++) {
                int best = -1;
                for (j = 0; j < nf; j++) if (fcyc[j] && (best < 0 || fcyc[j] > fcyc[best])) best = j;
                if (best < 0) break;
                printf("  %9.0f cycles/block %5.1f %%  %7.0f instr  CPI %.2f  fetch wait %7.0f  %s %s\n", (double)fcyc[best] / 10.0 / blocks,
                       100.0 * (double)fcyc[best] / (double)tot, (double)fins[best] / blocks,
                       (double)fcyc[best] / 10.0 / (double)(fins[best] ? fins[best] : 1), (double)ffetch[best] / 10.0 / blocks,
                       fsram[best] ? "SRAM " : "SDRAM", sym_func_name(best));
                fcyc[best] = 0;
            }
        }
        if (hot) {                                   /* the hottest instructions, in address order */
            uint32_t *sel = calloc((size_t)hot, 4), j, m;
            int n = 0;
            for (i = 0; i < hot; i++) {
                uint32_t best = 0, bv = 0;
                for (j = 0; j < HOT_N; j++) if (!(hot_cnt[j] & 0x80000000u) && hot_cyc[j] > bv) bv = hot_cyc[j], best = j;
                if (!bv) break;
                sel[n++] = best;
                hot_cnt[best] |= 0x80000000u;
            }
            for (i = 0; i < n; i++) for (m = (uint32_t)i + 1; m < (uint32_t)n; m++) if (sel[m] < sel[i]) { j = sel[i]; sel[i] = sel[m]; sel[m] = j; }
            for (i = 0; i < n; i++) {
                uint32_t h = sel[i], pc = h < 0x80000u ? 0x600000u + h * 2 : SRAM0_BASE + (h - 0x80000u) * 2;
                uint32_t c = hot_cyc[h];
                hot_cnt[h] &= 0x7FFFFFFFu;
                printf("  %08x %04x  %8.1f /blk  x%6.1f  %5.2f cyc  %s\n", (unsigned)pc, (unsigned)mem_peek(pc, 2), (double)c / 10.0 / blocks,
                       (double)hot_cnt[h] / blocks, (double)c / 10.0 / hot_cnt[h], sym_func_name(sym_func_at(pc)));
            }
        }
        if (sdtop >= 0) sd_report(sdtop, blocks);
        if (io_unknown && !quiet) printf("(peripheral reads answered 0: %llu)\n", (unsigned long long)io_unknown);
    }
    if (wf) fclose(wf);
    return 0;
}
