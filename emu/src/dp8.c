/* SPDX-License-Identifier: MIT
 * emu/out/dp8: the DP-008EX from its .101 (README.md "Full system"): the flash image and the flash loader's sections,
 * kboot called as the stock app_entry calls it (or the whole boot from the reset vector, -B), the kernel and the
 * application on the emulated chip with its peripherals. Outputs: the kernel log (UART0), the LCD (PNG / text), the
 * audio out (WAV, 44 100 Hz), the CPU load; inputs: a script of key / jog / fader events, an SD card image. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cf.h"
#include "elf.h"
#include "fw101.h"
#include "sys.h"
#include "sdcard.h"

#define RET_MAGIC 0x00000400u                  /* kboot returned to "app_entry": it did not start the kernel */

static void usage(void)
{
    fprintf(stderr,
            "usage: dp8 [options] IMAGE.101\n"
            "  -s SECS      emulated seconds (default 5)\n"
            "  -d SD.IMG    the SD card's image (tools/mkfat.py); without it, no card.  -w: write changes back\n"
            "  -i SCRIPT    input events (README.md: key, press, jog, pot, power, lcd, quit)\n"
            "  -W OUT.WAV   the audio out (IIS1 to the codec: 44 100 Hz, stereo)\n"
            "  -L OUT.PNG   the LCD at the end (-x N: the scale, default 4)\n"
            "  -t           the LCD as text at the end\n"
            "  -k FILE      the kernel log (UART0) to FILE (default stdout); -K: none\n"
            "  -e ELF       symbols (the kernel + application ELF, e.g. ../sloop/build/sl.elf): -f N the top N functions\n"
            "               and the CPU load (the idle task's share), from -p SECS on\n"
            "  -T name=v    a CPU timing (cf.h), -S name=v an SD timing (rd_us wr_us wrm_us stop_us gap_us)\n"
            "  -B           boot from the reset vector (the stock flash loader and early init) instead of calling kboot\n"
            "  -D           answer the DSP's handshakes (it is not emulated: without -D it is absent)\n"
            "  -q           no summary\n"
            "  env EMU_MISALIGN=N: the misaligned operands and the movem.l off their lines, the top N sites (from -p)\n");
    exit(2);
}

/* ---------------------------------------------------------------- the WAV */
static FILE *wav;
static uint32_t wav_frames;
static void wav_out(int16_t l, int16_t r)
{
    uint8_t b[4] = {(uint8_t)l, (uint8_t)((uint16_t)l >> 8), (uint8_t)r, (uint8_t)((uint16_t)r >> 8)};
    fwrite(b, 1, 4, wav);
    wav_frames++;
}
static void wav_hdr(FILE *f, uint32_t frames)      /* 44 100 Hz, 16-bit stereo, little endian on any host */
{
    uint32_t h[11] = {0x46464952, 36 + frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, 44100, 44100 * 4,
                      0x00100004, 0x61746164, frames * 4};
    int i;
    for (i = 0; i < 11; i++) {
        uint8_t b[4] = {(uint8_t)h[i], (uint8_t)(h[i] >> 8), (uint8_t)(h[i] >> 16), (uint8_t)(h[i] >> 24)};
        fwrite(b, 1, 4, f);
    }
}

/* ---------------------------------------------------------------- the script */
typedef struct { uint64_t t; int op, a, b; char s[200]; } sev_t;
enum { S_KEY, S_JOG, S_POT, S_POWER, S_FOOT, S_LCD, S_LCDTXT, S_QUIT, S_MARK };
static sev_t *sev;
static int nsev, sev_i;
static uint64_t sev_next = ~0ull;
static int quit;
static void sev_add(uint64_t t, int op, int a, int b, const char *s)
{
    sev = realloc(sev, sizeof *sev * (size_t)(nsev + 1));
    sev[nsev].t = t, sev[nsev].op = op, sev[nsev].a = a, sev[nsev].b = b;
    snprintf(sev[nsev].s, sizeof sev[nsev].s, "%s", s ? s : "");
    nsev++;
}
static int sev_cmp(const void *x, const void *y)
{
    const sev_t *a = x, *b = y;
    return a->t < b->t ? -1 : a->t > b->t ? 1 : (a < b ? -1 : 1);
}
static void script_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[400];
    int ln = 0;
    if (!f) { perror(path); exit(2); }
    while (fgets(line, sizeof line, f)) {
        double ts;
        char cmd[32], a1[200] = "", a2[64] = "";
        uint64_t t;
        int n;
        ln++;
        if (line[0] == '#' || sscanf(line, "%lf %31s %199s %63s", &ts, cmd, a1, a2) < 2) continue;
        t = (uint64_t)(ts * (double)sys_tps);
        if (!strcmp(cmd, "key") || !strcmp(cmd, "press")) {
            int k = sys_key_code(a1);
            if (k < 0) { fprintf(stderr, "%s:%d: no key %s\n", path, ln, a1); exit(2); }
            if (!strcmp(cmd, "press")) {
                n = a2[0] ? atoi(a2) : 100;
                sev_add(t, S_KEY, k, 1, 0);
                sev_add(t + MS(n), S_KEY, k, 0, 0);
            } else sev_add(t, S_KEY, k, strcmp(a2, "up") != 0, 0);
        } else if (!strcmp(cmd, "jog")) sev_add(t, S_JOG, atoi(a1), 0, 0);
        else if (!strcmp(cmd, "pot")) sev_add(t, S_POT, (int)strtol(a1, 0, 0), atoi(a2), 0);
        else if (!strcmp(cmd, "power")) sev_add(t, S_POWER, strcmp(a1, "up") != 0, 0, 0);
        else if (!strcmp(cmd, "foot")) sev_add(t, S_FOOT, strcmp(a1, "up") != 0, 0, 0);
        else if (!strcmp(cmd, "lcd")) sev_add(t, strcmp(a1, "text") ? S_LCD : S_LCDTXT, 0, 0, a1);
        else if (!strcmp(cmd, "mark")) sev_add(t, S_MARK, 0, 0, a1);
        else if (!strcmp(cmd, "quit")) sev_add(t, S_QUIT, 0, 0, 0);
        else { fprintf(stderr, "%s:%d: unknown command %s\n", path, ln, cmd); exit(2); }
    }
    fclose(f);
    qsort(sev, (size_t)nsev, sizeof *sev, sev_cmp);
    sev_next = nsev ? sev[0].t : ~0ull;
}
static int lcd_scale = 4;
static void script_run(void)
{
    while (sev_i < nsev && sev[sev_i].t <= cpu.t) {
        sev_t *e = &sev[sev_i++];
        switch (e->op) {
        case S_KEY: sys_key(e->a, e->b); break;
        case S_JOG: sys_jog(e->a); break;
        case S_POT: sys_pot(e->a, e->b); break;
        case S_POWER: sys_power_key(e->a); break;
        case S_FOOT: sys_foot(e->a); break;
        case S_LCD: if (lcd_png(e->s, lcd_scale)) fprintf(stderr, "dp8: cannot write %s\n", e->s); break;
        case S_LCDTXT: printf("[LCD at %.3f s]\n", (double)cpu.t / (double)sys_tps); lcd_text(stdout); break;
        case S_MARK: fprintf(stderr, "dp8: %.3f s %s\n", (double)cpu.t / (double)sys_tps, e->s); break;
        case S_QUIT: quit = 1; break;
        }
    }
    sev_next = sev_i < nsev ? sev[sev_i].t : ~0ull;
}

/* ---------------------------------------------------------------- the profile (-e, -f) */
static uint64_t *fcyc, *fins;
static uint64_t prof_other, prof_from, prof_total;
static void prof(uint32_t pc, uint32_t dt)
{
    if (cpu.t < prof_from) return;
    prof_total += dt;
    int i = sym_func_at(pc);
    if (i >= 0) fcyc[i] += dt, fins[i]++;
    else prof_other += dt;
}
static void prof_print(int top, uint64_t total)
{
    int n = sym_nfuncs(), k, i;
    uint64_t idle = 0;
    for (i = 0; i < n; i++)                         /* idle: FreeRTOS's, and SLOOP's CPU.LOG spinner (cpulog.c) */
        if (!strcmp(sym_func_name(i), "prvIdleTask") || !strcmp(sym_func_name(i), "spin_task")) idle += fcyc[i];
    printf("CPU: %.1f %% busy (idle tasks prvIdleTask + spin_task: %.1f %% of the time)\n",
           100.0 - 100.0 * (double)idle / (double)total, 100.0 * (double)idle / (double)total);
    printf("%-36s %8s %7s %6s\n", "function", "Mcycles", "%", "CPI");
    for (k = 0; k < top; k++) {
        int b = -1;
        for (i = 0; i < n; i++)
            if (fcyc[i] && (b < 0 || fcyc[i] > fcyc[b])) b = i;
        if (b < 0) break;
        printf("%-36s %8.2f %6.2f%% %6.2f\n", sym_func_name(b), (double)fcyc[b] / 1e7, 100.0 * (double)fcyc[b] / (double)total,
               fins[b] ? (double)fcyc[b] / 10.0 / (double)fins[b] : 0.0);
        fcyc[b] = 0;
    }
    if (prof_other) printf("%-36s %8.2f %6.2f%%\n", "(no symbol)", (double)prof_other / 1e7, 100.0 * (double)prof_other / (double)total);
}

/* ---------------------------------------------------------------- EMU_MISALIGN=N: the misaligned operands and the movem.l
 * that lose their line bursts, by site (PC), kind and memory zone, from -p SECS on. The zone: SRAM; the running task's
 * stack (FreeRTOS pxCurrentTCB: pxStack +48, name +52); the FreeRTOS heap (ucHeap); the pool (mempool.h); the static data
 * (.data/.bss: the object's name with -e); other. The extra time is the emulator's model (cf.c mem_rd / mem_wr). */
enum { Z_SRAM, Z_STACK, Z_HEAP, Z_POOL, Z_DATA, Z_OTHER, Z_N };
static const char *const ZN[Z_N] = {"SRAM", "stack", "heap", "pool", "data", "other"};
typedef struct { uint32_t pc, key, a, n; uint64_t pen; char task[13]; } mis_t;
static mis_t *mis_tab;
static uint32_t mis_cap = 1u << 16, mis_used, mis_top, mis_tcb, heap_lo, heap_hi;
static uint64_t mis_n[6][Z_N], mis_pen[6][Z_N], mov_n[2], mov_lost[2];   /* kinds: w odd, l 2mod4, l odd, (spare), movem */
typedef struct { char name[13]; uint64_t n, pen[4]; } tshift_t;          /* a stack moved by 0 / 4 / 8 / 12 bytes */
static tshift_t tsh[24];
static uint32_t ntsh;
static int zone_of(uint32_t a, int sram, char *task)
{
    uint32_t tcb, stk;
    task[0] = 0;
    if (sram) return Z_SRAM;
    if (mis_tcb && (tcb = mem_peek(mis_tcb, 4)) && (stk = mem_peek(tcb + 48, 4)) && a >= stk && a + 64 >= cpu.a[7] && a < stk + 65536u) {
        int i;
        for (i = 0; i < 12; i++) { uint32_t c = mem_peek(tcb + 52 + (uint32_t)i, 1); if (c < 32 || c > 126) break; task[i] = (char)c; }
        task[i] = 0;
        return Z_STACK;
    }
    if (a >= heap_lo && a < heap_hi) return Z_HEAP;
    if (a >= 0x10000u && a < 0x5F0000u) return Z_POOL;
    if (a >= 0x600000u && a < 0x800000u) return Z_DATA;
    return Z_OTHER;
}
static const char *obj_at(uint32_t a)
{
    int k;
    for (k = 0; k < nsyms; k++)
        if (!syms[k].func && syms[k].size && a >= syms[k].addr && a < syms[k].addr + syms[k].size) return syms[k].name;
    return "";
}
static void mis_hook(uint32_t pc, uint32_t a, int size, int wr, int sram, uint32_t pen)
{
    char task[13];
    int kind = size == 2 ? 0 : size == 4 ? ((a & 1) ? 2 : 1) : 4, z;
    uint32_t key, h;
    if (cpu.t < prof_from) return;
    z = zone_of(a, sram, task);
    if (size >= 16) {                                /* an SDRAM movem.l of size - 16 longs */
        uint32_t cnt = (uint32_t)size - 16, s, k, per = wr ? (uint32_t)(cf_t.sdram_wr - cf_t.sdram_wr_burst)
                                                         : (uint32_t)(cf_t.sdram_rd_l - cf_t.sdram_burst);
        mov_n[wr]++;
        if (z == Z_STACK) {
            for (k = 0; k < ntsh && strcmp(tsh[k].name, task); k++) ;
            if (k == ntsh && ntsh < 24) memcpy(tsh[ntsh++].name, task, sizeof task);
            if (k < ntsh) {
                tsh[k].n++;
                for (s = 0; s < 4; s++) tsh[k].pen[s] += cf_movem_lost(a - 4u * s, cnt) * per;
            }
        }
        if (!pen) return;
        mov_lost[wr]++;
        size = 16;
    }
    mis_n[kind][z]++, mis_pen[kind][z] += pen;
    key = (uint32_t)kind | (uint32_t)wr << 3 | (uint32_t)z << 4;
    for (h = (pc * 2654435761u ^ key * 40503u) & (mis_cap - 1);; h = (h + 1) & (mis_cap - 1)) {
        mis_t *m = &mis_tab[h];
        if (!m->n) {
            if (mis_used * 2 > mis_cap) return;
            m->pc = pc, m->key = key, m->a = a;
            memcpy(m->task, task, sizeof task);
            mis_used++;
        }
        if (m->pc == pc && m->key == key) { m->n++, m->pen += pen; return; }
    }
}
static int mis_cmp(const void *x, const void *y)
{
    const mis_t *p = x, *q = y;
    return p->pen < q->pen ? 1 : p->pen > q->pen ? -1 : 0;
}
static void mis_print(uint64_t span)
{
    static const char *const KN[6] = {"word odd", "long 2 mod 4", "long odd", "", "movem.l off line", ""};
    uint64_t tot = 0;
    uint32_t k, z, i, out = 0;
    printf("misaligned operands, from %.3f s (%.3f s, %.1f M cycles):\n", (double)prof_from / (double)sys_tps,
           (double)span / (double)sys_tps, (double)span / 1e7);
    printf("  data accesses: SDRAM %llu rd %llu wr, SRAM %llu rd %llu wr\n", (unsigned long long)cf_dacc[0][0],
           (unsigned long long)cf_dacc[0][1], (unsigned long long)cf_dacc[1][0], (unsigned long long)cf_dacc[1][1]);
    printf("  SDRAM movem.l (4+ longs): rd %llu, %llu off their lines; wr %llu, %llu off their lines\n",
           (unsigned long long)mov_n[0], (unsigned long long)mov_lost[0], (unsigned long long)mov_n[1], (unsigned long long)mov_lost[1]);
    printf("  %-18s %-6s %10s %12s %7s\n", "kind", "zone", "count", "extra Mcyc", "% CPU");
    for (k = 0; k < 6; k++)
        for (z = 0; z < Z_N; z++)
            if (mis_n[k][z]) {
                tot += mis_pen[k][z];
                printf("  %-18s %-6s %10llu %12.3f %6.2f%%\n", KN[k], ZN[z], (unsigned long long)mis_n[k][z],
                       (double)mis_pen[k][z] / 1e7, span ? 100.0 * (double)mis_pen[k][z] / (double)span : 0);
            }
    printf("  total extra: %.3f M cycles, %.2f %% of the CPU\n", (double)tot / 1e7, span ? 100.0 * (double)tot / (double)span : 0);
    printf("  stacks: what their SDRAM movem.l lose (M cycles) with the stack moved down 0 / 4 / 8 / 12 bytes (a build's frames do this):\n");
    for (k = 0; k < ntsh; k++)
        printf("    %-12s %9llu movem  %8.3f %8.3f %8.3f %8.3f\n", tsh[k].name, (unsigned long long)tsh[k].n, (double)tsh[k].pen[0] / 1e7,
               (double)tsh[k].pen[1] / 1e7, (double)tsh[k].pen[2] / 1e7, (double)tsh[k].pen[3] / 1e7);
    qsort(mis_tab, mis_cap, sizeof *mis_tab, mis_cmp);
    printf("  %-34s %-16s %-2s %-12s %-9s %-24s %9s %9s\n", "site", "kind", "rw", "zone", "addr", "object", "count", "Kcyc");
    for (i = 0; i < mis_cap && out < mis_top && mis_tab[i].n; i++, out++) {
        mis_t *m = &mis_tab[i];
        int f = sym_func_at(m->pc), zz = (int)(m->key >> 4);
        char site[64], zone[24];
        snprintf(site, sizeof site, "%s+%x", f >= 0 ? sym_func_name(f) : "?", f >= 0 ? (unsigned)(m->pc - sym_func_addr(f)) : (unsigned)m->pc);
        snprintf(zone, sizeof zone, "%s%s%s", ZN[zz], m->task[0] ? ":" : "", m->task);
        printf("  %-34s %-16s %-2s %-12s %08x  %-24.24s %9u %9.1f\n", site, KN[m->key & 7], (m->key >> 3 & 1) ? "w" : "r", zone,
               (unsigned)m->a, zz == Z_DATA ? obj_at(m->a) : "", (unsigned)m->n, (double)m->pen / 1e4);
    }
}

static uint32_t ring[256], ring_sp[256], ring_i;                 /* EMU_RING=1: the last 256 PCs, shown at a fault */
static int ring_on;
static void exc_hook(uint32_t vec, uint32_t pc, uint32_t sr)   /* the faults (not the interrupts, traps) */
{
    static const char *const N[16] = {"", "", "access error", "address error", "illegal instruction", "divide by zero",
                                      "", "", "privilege violation", "trace", "line A", "line F", "debug", "", "format error", ""};
    static int n;
    if (vec < 2 || vec > 15 || n++ > 20) return;
    fprintf(stderr, "dp8: %.6f s: exception %u (%s) at pc %08x (op %04x), sr %04x, a7 %08x\n", (double)cpu.t / (double)sys_tps,
            (unsigned)vec, N[vec], (unsigned)pc, (unsigned)mem_peek(pc, 2), (unsigned)sr, (unsigned)cpu.a[7]);
    if (ring_on) {
        uint32_t k, last = 0;
        for (k = 0; k < 256; k++) {
            uint32_t p = ring[(ring_i + k) & 255], sp = ring_sp[(ring_i + k) & 255];
            int f = nsyms ? sym_func_at(p) : -1;
            if (p - last > 8 || k > 240)
                fprintf(stderr, "   %08x %s+%x  sp %08x\n", (unsigned)p, f >= 0 ? sym_func_name(f) : "?",
                        f >= 0 ? (unsigned)(p - sym_func_addr(f)) : 0, (unsigned)sp);
            last = p;
        }
    }
}

int main(int argc, char **argv)
{
    const char *image = 0, *sd = 0, *script = 0, *wavp = 0, *png = 0, *klogp = 0, *elfp = 0;
    double secs = 5;
    int text = 0, quiet = 0, top = 0, sd_wr = 0, reset_boot = 0, nolog = 0, a;
    fw101_info_t inf;
    uint32_t entry;
    clock_t c0;
    uint64_t t_end;
    for (a = 1; a < argc; a++) {
        const char *o = argv[a];
        if (o[0] != '-') { image = o; continue; }
        if (!strcmp(o, "-t")) text = 1;
        else if (!strcmp(o, "-q")) quiet = 1;
        else if (!strcmp(o, "-w")) sd_wr = 1;
        else if (!strcmp(o, "-B")) reset_boot = 1;
        else if (!strcmp(o, "-D")) sys_dsp_ack = 1;
        else if (!strcmp(o, "-K")) nolog = 1;
        else if (a + 1 >= argc) usage();
        else if (!strcmp(o, "-s")) secs = atof(argv[++a]);
        else if (!strcmp(o, "-d")) sd = argv[++a];
        else if (!strcmp(o, "-i")) script = argv[++a];
        else if (!strcmp(o, "-W")) wavp = argv[++a];
        else if (!strcmp(o, "-L")) png = argv[++a];
        else if (!strcmp(o, "-x")) lcd_scale = atoi(argv[++a]);
        else if (!strcmp(o, "-k")) klogp = argv[++a];
        else if (!strcmp(o, "-e")) elfp = argv[++a];
        else if (!strcmp(o, "-f")) top = atoi(argv[++a]);
        else if (!strcmp(o, "-p")) prof_from = (uint64_t)(atof(argv[++a]) * (double)sys_tps);
        else if (!strcmp(o, "-T")) { if (!cf_timing_set(argv[++a])) { fprintf(stderr, "dp8: no timing %s\n", argv[a]); return 2; } }
        else if (!strcmp(o, "-S")) {
            char n[32];
            unsigned v;
            if (sscanf(argv[++a], "%31[^=]=%u", n, &v) != 2) usage();
            if (!strcmp(n, "rd_us")) sd_t.rd_us = v;
            else if (!strcmp(n, "wr_us")) sd_t.wr_us = v;
            else if (!strcmp(n, "wrm_us")) sd_t.wrm_us = v;
            else if (!strcmp(n, "stop_us")) sd_t.stop_us = v;
            else if (!strcmp(n, "gap_us")) sd_t.gap_us = v;
            else usage();
        } else usage();
    }
    if (!image) usage();
    if (getenv("EMU_SDTRACE")) sd_trace = 1;
    sys_init();
    cf_cacr_ic = 1;
    cf_exc_hook = exc_hook;
    ring_on = getenv("EMU_RING") != 0;
    if (getenv("EMU_WATCH")) cf_watch = (uint32_t)strtoul(getenv("EMU_WATCH"), 0, 16);
    sys_uart_log = nolog ? 0 : klogp ? fopen(klogp, "w") : stdout;
    if (klogp && !sys_uart_log) { perror(klogp); return 2; }
    if (fw101_load(image, &inf)) return 1;
    if (!quiet)
        fprintf(stderr, "dp8: %s: %.8s v%u.%02u build %u, %u bytes, sum32 %s\n", image, inf.magic, inf.version / 100,
                inf.version % 100, inf.build, inf.image_n, inf.sum_ok ? "ok" : "BAD");
    sd_reset();
    if (sd && sd_attach(sd, sd_wr)) return 1;
    if (elfp) {
        elf_symbols_only = 1;
        if (elf_load(elfp, &entry)) return 1;
        fcyc = calloc((size_t)sym_nfuncs() + 1, 8);
        fins = calloc((size_t)sym_nfuncs() + 1, 8);
        if (top) cf_prof = prof;
    }
    if (getenv("EMU_MISALIGN")) {
        const sym_t *x;
        mis_top = (uint32_t)atoi(getenv("EMU_MISALIGN"));
        mis_tab = calloc(mis_cap, sizeof *mis_tab);
        if (elfp) {
            if ((x = sym_find("pxCurrentTCB"))) mis_tcb = x->addr;
            if ((x = sym_find("ucHeap"))) heap_lo = x->addr, heap_hi = x->addr + x->size;
        }
        cf_mis = mis_hook;
    }
    if (reset_boot) {                               /* the reset vector: SP = flash[0], PC = flash[1] */
        cf_reset(mem_peek(FLASH_BASE + 4, 4), mem_peek(FLASH_BASE, 4));
        cpu.vbr = 0, cpu.cacr = 0;
    } else {                                        /* the flash loader's work, then kboot as app_entry calls it */
        uint32_t sp = mem_peek(FLASH_BASE, 4), hook;
        int n = fw101_sections(!quiet && getenv("EMU_DEBUG") != 0);
        if (n <= 0) { fprintf(stderr, "dp8: no section table in the image\n"); return 1; }
        if (mem_peek(0x3314C, 2) != 0x4EF9) {
            fprintf(stderr, "dp8: no kboot hook at 0x3314c (a stock image? try -B)\n");
            return 1;
        }
        hook = mem_peek(0x3314E, 4);
        sp -= 64;
        mem_poke(sp, RET_MAGIC, 4);                 /* the return address */
        mem_poke(sp + 4, 0, 4);                     /* mode 0: the boot key check */
        cf_reset(hook, sp);
        cpu.cacr = 0x81000500u;                     /* as the flash loader leaves it */
        cf_stop_pc = RET_MAGIC;
    }
    cpu.sr = 0x2700;
    if (wavp) {
        wav = fopen(wavp, "wb");
        if (!wav) { perror(wavp); return 2; }
        wav_hdr(wav, 0);
        sys_audio_out = wav_out;
    }
    if (script) script_load(script);
    t_end = (uint64_t)(secs * (double)sys_tps);
    c0 = clock();
    while (cpu.t < t_end && !quit) {
        if (cpu.t >= sys_next) sys_sync();
        if (cpu.t >= sev_next) script_run();
        sys_irq_present();
        if (ring_on) ring_sp[ring_i & 255] = cpu.a[7], ring[ring_i++ & 255] = cpu.pc;
        if (!cf_step()) break;
        if (ring_on) {                               /* (an odd SP lives one instruction: move.b -(sp) + subq #3) */
            static int odd;
            odd = (cpu.a[7] & 1) ? odd + 1 : 0;
            if (odd > 1) { fprintf(stderr, "dp8: odd sp %08x\n", (unsigned)cpu.a[7]); exc_hook(14, cpu.fault_pc, cpu.sr); break; }
        }
        if (cpu.stopped) {                          /* STOP: on to the next event */
            uint64_t n = sys_next < sev_next ? sys_next : sev_next;
            if (n > t_end) n = t_end;
            if (n > cpu.t) cpu.t = n;
        }
    }
    if (cpu.halted) {
        if (cpu.pc == RET_MAGIC || cpu.fault_pc == RET_MAGIC)
            fprintf(stderr, "dp8: kboot returned: no kernel started (payload checksum, or a key held)\n");
        else
            fprintf(stderr, "dp8: halted at %08x (op %04x), %.3f s\n", (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op,
                    (double)cpu.t / (double)sys_tps);
    }
    if (wav) { fseek(wav, 0, SEEK_SET); wav_hdr(wav, wav_frames); fclose(wav); }
    if (png && lcd_png(png, lcd_scale)) fprintf(stderr, "dp8: cannot write %s\n", png);
    if (text) lcd_text(stdout);
    if (sys_uart_log && sys_uart_log != stdout) fclose(sys_uart_log);
    if (sd_wr) sd_flush();
    fflush(stdout);
    if (!quiet) {
        double wall = (double)(clock() - c0) / CLOCKS_PER_SEC, emu = (double)cpu.t / (double)sys_tps;
        fprintf(stderr, "dp8: %.3f s emulated in %.1f s (%.2f x real time), %.1f M instructions (%.1f MIPS)\n", emu, wall,
                wall > 0 ? emu / wall : 0, (double)cpu.insns / 1e6, wall > 0 ? (double)cpu.insns / 1e6 / wall : 0);
        fprintf(stderr, "dp8: pc %08x sr %04x\n", (unsigned)cpu.pc, (unsigned)cpu.sr);
        fprintf(stderr, "dp8: audio %u frames out, %u underrun, %u to the DSP; SD %llu commands, %llu reads, %llu writes; "
                        "LEDs %04x; I-cache %.1f %% misses\n",
                (unsigned)sys_audio_frames, (unsigned)sys_audio_under, (unsigned)sys_send_frames,
                (unsigned long long)sd_cmds, (unsigned long long)sd_reads, (unsigned long long)sd_writes,
                (unsigned)sys_leds, ic.hits + ic.misses ? 100.0 * (double)ic.misses / (double)(ic.hits + ic.misses) : 0);
    }
    if (elfp && top && prof_total) {
        printf("profile from %.3f s to %.3f s:\n", (double)prof_from / (double)sys_tps, (double)cpu.t / (double)sys_tps);
        prof_print(top, prof_total);
    }
    if (cf_mis) mis_print(cpu.t > prof_from ? cpu.t - prof_from : 0);
    return cpu.halted && cpu.fault_pc != RET_MAGIC ? 1 : 0;
}
