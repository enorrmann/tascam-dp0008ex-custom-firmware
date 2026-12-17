/* SPDX-License-Identifier: MIT
 * emu/dspbench: the effects DSP (an MCF5253-family ColdFire V2 at 118.5 MHz, 128 KB of one-cycle SRAM) running its
 * real program: the effects runtime (drum_machine/dsp/fx/rt.c) and a module, loaded over the UART as the kernel does.
 *   dspbench RT.elf MODULE.{elf,bin} [-d DIV] [-s SECS] [-p ID=V]... [-P SECS:ID=V]... [-i IN.raw] [-o OUT.raw] [-m MODE]
 *            [-f N] [-g] [-x] [-q]
 *   -d  the rate divider (default 2)          -p  a parameter sent after the load   -P  one sent later, at SECS
 *   -i  the send, 44.1 kHz stereo int16 big endian (default: noise bursts, half a second every 2)
 *   -x  the half-rate kernel's link of a FXH_MUX module: two stereo pairs alternate, the second tagged (fxapi.h);
 *       the second pair's left is the same noise
 *   -o  the return, the same format            -m  FXC_MODE after the load (0 run, 1 mute, 2 thru)
 *   -a  the input N frames later (which frames a divider pairs depends on when the runtime started)
 *   -F  the N costliest instructions in the DSP's SRAM (address, function, share, cycles an execution): the inner
 *       loops' instruction by instruction, next to objdump -d
 *   -L  "PDIR2 full" still reads set N cycles after the read that emptied the FIFO (a guess at the chip's 1.58 noise:
 *       a runtime that reads again at once takes a frame that is not there and writes one more to the TX FIFO)
 *   -S  the TX FIFO in samples: six, a write takes two (L R), the transmitter takes L at a frame's start and R half
 *       a frame later; a write without room for both is lost (1.59: the chip's `un` flag counts these overruns)
 *   -T  the TX FIFO's depth in frames (default 6: a write to a full FIFO is lost and counted as an underrun)
 *   -f  the N costliest functions              -g  the longest gaps between two looks at the audio FIFO, with their PC
 *   -n  the module alone, N frames a call at its own rate, no runtime: cycles a frame, the worst call; -o writes the
 *       module's frames, so two builds of a module compare word by word (cmp), whatever their images' size; host->aux
 *       (FXH_MUX) is 0, with -x the send's L.  Parameters arrive at fixed frames here: through the runtime (no -n) they
 *       land when the UART's bytes do, so two builds whose set_param() differs in time may differ by a block
 * Modelled: the IIS FIFOs (six frames, over / underrun), the UART's three-byte receiver at 36 KB/s (overrun), TIMER0,
 * the core's cycles (cf.c, the main CPU's model: the DSP's own is the same core; the chip check is the reverb's load,
 * 43 % on the unit at 22.05 kHz).  Load = the time not spent polling an empty FIFO. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "elf.h"

#define HZ      118500000.0
#define FRAME   ((uint64_t)(HZ * 10.0 / 44100.0))     /* tenths of a cycle */
#define UBYTE   ((uint64_t)(HZ * 10.0 / 36400.0))
#define SLOT    0x700400u
#define RT      0x70B000u

static uint32_t rxf[6], txf[6];
static int rxn, txn, tx_on, tx_depth = 6, full_lag;   /* -L: "PDIR2 full" still set N cycles after the read that emptied it */
static uint64_t last_rd;
/* -S: the TX FIFO counted in samples (6), a write taking two (L R), the transmitter taking L at the frame's start
 * and R half a frame later; a write without two free entries is lost (an overrun, the ISTAT bit 29 flag) */
static int smode, txs;
/* the audio interrupt controller (the 1.59 runtime's link_isr): INTERRUPTEN, INTPRI0, INTBASE; "PDIR2 full" is
 * secondary interrupt 1, at its INTPRI0 level, vector INTBASE + 1 */
static uint32_t int_en, int_pri0, int_base = 64;
static void run_to_now(void);
static void link_irq(void)
{
    if (int_en & 2) {                              /* "PDIR2 full" asserted while a frame waits */
        uint32_t lvl = (int_pri0 >> 4) & 7;
        run_to_now();
        if (rxn && lvl && lvl > ((cpu.sr >> 8) & 7)) cpu.ipl_pending = lvl, cpu.ipl_vector = int_base + 1;
    }
}
static uint64_t next_half;
static uint32_t s_ovr, s_und;
static uint32_t ghost;           /* -T: the TX FIFO's frames (the chip's own in question, 1.59) */
static uint32_t last_out, istat, ovr, und, uovr, g_ovr, g_und;
static uint8_t ufifo[3];
static int un;
static uint8_t *ub;                                  /* the bytes to send, each with its earliest time */
static uint64_t *ubt;
static size_t ubn, ubw;
static uint64_t next_frame, next_byte, idle, last_look, last_empty, gap[8], loaded_t;
static uint32_t gap_pc[8], gap_ret[8], gap_end[8], frame_no, last_pc, last_ret;
static int in_empty, muxed;
static FILE *fi, *fo;
static uint32_t rng = 1;
static int measuring, in_off, chk = -1;
/* the FX_STATS runtime's status reports ('D' 'S' 80 bytes sum8: 20 words): good / bad, and the last one's words */
static int rp_state, rp_k;
static uint8_t rp_b[80], rp_sum;
static uint32_t rp_good, rp_bad, rp_w[20];
static void rp_byte(uint8_t b)
{
    if (rp_state == 0) { rp_state = b == 'D'; return; }
    if (rp_state == 1) { rp_state = b == 'S' ? 2 : b == 'D'; rp_k = 0; rp_sum = 0; return; }
    if (rp_k < 80) { rp_b[rp_k++] = b; rp_sum += b; return; }
    if (b == rp_sum) {
        int i;
        rp_good++;
        for (i = 0; i < 20; i++) rp_w[i] = (uint32_t)rp_b[4 * i] << 24 | rp_b[4 * i + 1] << 16 | rp_b[4 * i + 2] << 8 | rp_b[4 * i + 3];
    } else rp_bad++;
    rp_state = 0;
}
static uint32_t uw;

static void frame(void)
{
    uint32_t x = 0, fr = frame_no - (uint32_t)in_off, k = muxed ? fr & ~1u : fr;
    if (!measuring || frame_no < (uint32_t)in_off) {  /* silence while the module settles */
    } else if (fi) {
        uint8_t b[4];
        if (fread(b, 1, 4, fi) == 4) x = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    } else if (k % 88200u < 22050u) {
        if (!muxed || !(fr & 1)) rng = rng * 1664525u + 1013904223u;
        x = (uint32_t)((int32_t)rng >> 18 << 16) | ((uint32_t)((int32_t)(rng << 13) >> 18) & 0xffff);
    }
    if (muxed && measuring && frame_no >= (uint32_t)in_off && (fr & 1)) x = (x & 0xffff0000u) | 0x5aa5u;
    frame_no++;
    if (rxn < 6) rxf[rxn++] = x;
    else { istat |= 1u << 10; if (measuring) ovr++; else g_ovr++; }
    if (smode) {
        if (txs) txs--;
        else if (tx_on) { istat |= 1u << 29; if (measuring) und++, s_und++; else g_und++; }
    } else if (txn) { last_out = txf[0]; memmove(txf, txf + 1, sizeof txf - 4); txn--; }
    else if (tx_on) { istat |= 1u << 29; if (measuring) und++; else g_und++; }
    if (fo && measuring) {
        uint8_t b[4] = {(uint8_t)(last_out >> 24), (uint8_t)(last_out >> 16), (uint8_t)(last_out >> 8), (uint8_t)last_out};
        fwrite(b, 1, 4, fo);
    }
}
static void run_to_now(void)
{
    for (;;) {
        if (smode && next_half <= next_frame && cpu.t >= next_half) {     /* R: the frame's word leaves */
            if (txs) { txs--; if (txn) { last_out = txf[0]; memmove(txf, txf + 1, sizeof txf - 4); txn--; } }
            else if (tx_on) { istat |= 1u << 29; if (measuring) und++, s_und++; else g_und++; }
            next_half += FRAME;
        } else if (cpu.t >= next_frame) { frame(); next_frame += FRAME; }
        else break;
    }
    while (cpu.t >= next_byte) {
        if (ubw < ubn && cpu.t >= ubt[ubw]) {
            if (un < 3) ufifo[un++] = ub[ubw];
            else uovr++;
            ubw++;
        }
        next_byte += UBYTE;
    }
}
static uint32_t io_rd(uint32_t a, int s)
{
    run_to_now();
    switch (a) {
    case 0x80000098u: {
        uint64_t d = cpu.t - last_look;
        uint32_t ret = 0;
        {   /* the look's caller (rt_io is called from the loop, block() and the modules' host->io): the first code
             * address on the stack outside the looking function */
            uint32_t k;
            int f = sym_func_at(cpu.fault_pc);
            for (k = 0; k < 12; k++) {
                uint32_t w = mem_peek(cpu.a[7] + 4 * k, 4);
                if (((w >= SLOT && w < 0x708000u) || (w >= RT && w < 0x70D000u)) && sym_func_at(w) >= 0 &&
                    sym_func_at(w) != f) { ret = w; break; }
            }
        }
        if (measuring) {
            int i, j;
            for (i = 0; i < 8 && d <= gap[i]; i++) ;
            if (i < 8) {
                for (j = 7; j > i; j--) gap[j] = gap[j - 1], gap_pc[j] = gap_pc[j - 1], gap_ret[j] = gap_ret[j - 1], gap_end[j] = gap_end[j - 1];
                gap[i] = d, gap_pc[i] = last_pc, gap_ret[i] = last_ret, gap_end[i] = ret;
            }
        }
        last_look = cpu.t;
        last_pc = cpu.fault_pc;
        last_ret = ret;
        if (!rxn) {
            if (in_empty && cpu.t - last_empty < 2500 && measuring) idle += cpu.t - last_empty;
            last_empty = cpu.t;
            in_empty = 1;
        } else in_empty = 0;
        return istat | (rxn || (full_lag && cpu.t - last_rd < (uint64_t)full_lag * 10) ? 2u : 0u);
    }
    case 0x80000074u: {
        uint32_t x = rxf[0];
        if (rxn) { memmove(rxf, rxf + 1, sizeof rxf - 4); rxn--; }
        else if (measuring) ghost++;                 /* a read of the empty FIFO (-L) */
        last_rd = cpu.t;
        return x;
    }
    case 0x40000204u: return (un ? 1u : 0u) | 4u;
    case 0x400001c4u: return 4u;
    case 0x4000020cu: { uint32_t x = ufifo[0]; if (un) { ufifo[0] = ufifo[1]; ufifo[1] = ufifo[2]; un--; } return x; }
    case 0x4000014cu: return (uint32_t)(cpu.t / 10 / 512) & 0xffff;
    case 0x80000094u: return int_en;
    case 0x80000140u: return int_pri0;
    case 0x8000016bu: return int_base;
    case 0x4000018cu: return (uint32_t)(cpu.t / 10 / 2) & 0xffff;      /* TCN1 at bus / 1 (1.59 runtime) */
    default: (void)s; return 0;
    }
}
static void io_wr(uint32_t a, uint32_t v, int s)
{
    (void)s;
    run_to_now();
    if (a == 0x80000074u) {
        tx_on = 1;
        if (smode) {
            static int dbg = -1;
            if (dbg < 0) dbg = getenv("DSPB_DBG") ? 40 : 0;
            if (dbg && measuring) { dbg--; fprintf(stderr, "wr txs %d txn %d t-frame %.2f\n", txs, txn, (double)(cpu.t + FRAME - next_frame) / FRAME); }
            if (txs + 2 <= 6 && txn < 6) { txf[txn++] = v; txs += 2; }
            else { istat |= 1u << 29; if (measuring) und++, s_ovr++; }
        } else if (txn < tx_depth) txf[txn++] = v;
        else if (measuring) und++;                   /* an overrun of the TX FIFO */
    } else if (a == 0x80000098u) istat &= ~v;
    else if (a == 0x80000094u) int_en = v;
    else if (a == 0x80000140u) int_pri0 = v;
    else if (a == 0x8000016bu) int_base = v & 0xff;
    else if (a == 0x4000020cu || a == 0x400001ccu) {   /* the CHECK=1 runtime: 'C' n ~n */
        rp_byte((uint8_t)v);
        uw = (uw << 8 | (v & 255)) & 0xffffff;
        if (uw >> 16 == 'C' && ((uw >> 8 ^ uw) & 255) == 255) chk = (int)(uw >> 8 & 255);
    } else if (a == 0x80000014u && (v & 0x800)) { if (smode) txn = txs = 0; else txn = 1, txf[0] = 0; }
    else if (a == 0x80000030u && (v & 0x200)) rxn = 0;
}

static void ubyte(uint8_t b, uint64_t at)
{
    if (!(ubn & 4095)) { ub = realloc(ub, ubn + 4096); ubt = realloc(ubt, (ubn + 4096) * 8); }
    ub[ubn] = b;
    ubt[ubn++] = at;
}
static void ucmd(int c, const uint8_t *d, uint32_t n, uint64_t at)
{
    uint32_t sum = (uint32_t)c + (n >> 8) + (n & 255), k;
    ubyte(0xa5, at), ubyte(0x5a, at), ubyte(0x46, at), ubyte((uint8_t)c, at), ubyte((uint8_t)(n >> 8), at), ubyte((uint8_t)n, at);
    for (k = 0; k < n; k++) ubyte(d[k], at), sum += d[k];
    ubyte((uint8_t)(sum >> 8), at), ubyte((uint8_t)sum, at);
}
static void uparam(const char *e, uint64_t at)
{
    int id = atoi(e), v = atoi(strchr(e, '=') + 1);
    uint8_t d[3] = {(uint8_t)id, (uint8_t)(v >> 8), (uint8_t)v};
    ucmd(2, d, 3, at);
}

static int itop;
static uint64_t *fcyc, *icyc, *icnt;               /* -F: by halfword of the DSP's 128 KB */
static void prof(uint32_t pc, uint32_t dt)
{
    int f;
    if (!measuring) return;
    if (icyc && pc - 0x700000u < 0x20000u) icyc[(pc - 0x700000u) >> 1] += dt, icnt[(pc - 0x700000u) >> 1]++;
    if ((f = sym_func_at(pc)) < 0) return;
    fcyc[f] += dt;
}
static void top_instr(int n, double secs)
{
    int i;
    for (i = 0; i < n; i++) {
        uint32_t j, best = 0;
        for (j = 1; j < 0x10000u; j++) if (icyc[j] > icyc[best]) best = j;
        if (!icyc[best]) break;
        printf("  %08x %-16s %5.2f %%  %5.1f cycles\n", (unsigned)(0x700000u + 2 * best), sym_func_name(sym_func_at(0x700000u + 2 * best)),
               100.0 * (double)icyc[best] / (secs * HZ * 10), (double)icyc[best] / 10 / (double)icnt[best]);
        icyc[best] = 0;
    }
}

/* ---- the module alone (-n): init(), set_param() and process() called as the runtime does, alloc() and avail() here */
#define RET     0x70AC00u
#define HOSTS   0x70AD00u
#define AUXBUF  0x70AD40u                             /* host->aux: 48 values */
#define WORKBUF 0x708000u                             /* host->work: FX_WORK (256) words, where rt.c has it */
#define IOBUF   0x70AE00u                             /* 48 frames */
static uint32_t pa = 0x70E000u, pb = 0x703C00u;
static double gcall(uint32_t f, uint32_t na, const uint32_t *a)
{
    uint64_t t = cpu.t;
    cpu.a[7] = 0x70E000u - 64;
    while (na) { cpu.a[7] -= 4; mem_poke(cpu.a[7], a[--na], 4); }
    cpu.a[7] -= 4;
    mem_poke(cpu.a[7], RET, 4);
    cpu.pc = f;
    while (cpu.pc != RET) {
        uint32_t w = cpu.pc - RET, n, r = 0;
        if (w == 16 || w == 32 || w == 48) {          /* alloc, avail, io */
            if (w == 16) {
                n = (mem_peek(cpu.a[7] + 4, 4) + 3) & ~3u;
                if (pb + n <= 0x708000u) r = pb, pb += n;
                else if (pa + n <= 0x720000u) r = pa, pa += n;
                if (r) memset(mem_ptr(r, 4), 0, n);
            } else if (w == 32) r = 0x720000u - pa > 0x708000u - pb ? 0x720000u - pa : 0x708000u - pb;
            else {
                uint64_t d = cpu.t - last_look;
                if (d > gap[0] && last_look >= t) gap[0] = d;
                last_look = cpu.t;
                r = cpu.d[0];
            }
            cpu.d[0] = cpu.a[0] = r;
            cpu.pc = mem_peek(cpu.a[7], 4);
            cpu.a[7] += 4;
            continue;
        }
        link_irq();
        if (!cf_step()) { fprintf(stderr, "dspbench: halted at %08x (op %04x)\n", (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op); exit(1); }
        if (cpu.emac_bad) { fprintf(stderr, "dspbench: an EMAC mode the model does not cover\n"); exit(1); }
    }
    return (double)(cpu.t - t) / 10;
}
static void gpar(uint32_t set, const char *e)
{
    uint32_t a[2] = {(uint32_t)atoi(e), (uint32_t)atoi(strchr(e, '=') + 1)};
    gcall(set, 2, a);
}
static int alone(uint32_t nf, uint32_t d, double secs, const char **par, int np, const char **lpar, int nl)
{
    const uint32_t P = SLOT + 40 + 32 * 20;
    uint32_t init = mem_peek(P, 4), set = mem_peek(P + 4, 4), proc = mem_peek(P + 8, 4), fs = 44100u / d, k, a[3], N = (uint32_t)(secs * fs);
    double sum = 0, worst = 0;
    int i;
    cf_reset(0, 0x70E000u);
    cpu.sr = 0x2700;
    { const uint32_t h[9] = {fs, d, RET + 16, RET + 32, 0x12000, 0x4400, RET + 48, AUXBUF, WORKBUF}; for (i = 0; i < 9; i++) mem_poke(HOSTS + 4 * (uint32_t)i, h[i], 4); }
    a[0] = HOSTS;
    gcall(init, 1, a);
    if (cpu.d[0]) { fprintf(stderr, "dspbench: init() failed (memory?)\n"); return 1; }
    for (i = 0; i < np; i++) gpar(set, par[i]);
    measuring = 1;
    gap[0] = 0;                                      /* (init() runs with no audio to miss) */
    for (k = 0; k + nf <= N; k += nf) {
        double c;
        uint32_t j;
        for (i = 0; i < nl; i++) {
            uint32_t at = (uint32_t)(atof(lpar[i]) * fs);
            if (at >= k && at < k + 48 && k % 48 == 0) gpar(set, strchr(lpar[i], ':') + 1);   /* the same frame for any n that divides 48 */
        }
        for (j = 0; j < 2 * nf; j++) {
            rng = rng * 1664525u + 1013904223u;
            mem_poke(IOBUF + 4 * j, (k + j / 2) % fs < fs / 4 ? (uint32_t)((int32_t)rng >> 18) : 0, 4);
            if (j & 1) mem_poke(AUXBUF + 2 * (j - 1), muxed ? mem_peek(IOBUF + 4 * (j - 1), 4) : 0, 4);   /* -x: aux = L */
        }
        a[0] = a[1] = IOBUF;
        a[2] = nf;
        c = gcall(proc, 3, a);
        sum += c;
        if (c > worst) worst = c;
        if (fo) for (j = 0; j < 2 * nf; j++) { uint32_t v = mem_peek(IOBUF + 4 * j, 4); uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v}; fwrite(b, 1, 2, fo); }
    }
    if (fo) fclose(fo);
    if (itop) top_instr(itop, secs * (double)k / (double)N);
    printf("module alone, %u frames a call: %.0f cycles a frame, %.1f %% of the DSP at %u Hz; the worst call %.0f; %.0f between two looks at the link; pools: A %u B %u B free\n",
           (unsigned)nf, sum / k, sum / k * fs / HZ * 100, (unsigned)fs, worst, (double)gap[0] / 10, (unsigned)(0x720000u - pa), (unsigned)(0x708000u - pb));
    return 0;
}

int main(int argc, char **argv)
{
    const char *f[2] = {0, 0}, *par[64], *lpar[64];
    int nf = 0, np = 0, nl = 0, a, top = 0, nalone = 0, gaps = 0, mode = -1, quiet = 0, i;
    double secs = 4;
    uint32_t e;
    uint8_t d = 2, img[0x4000];
    size_t n;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-d") && a + 1 < argc) d = (uint8_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "-s") && a + 1 < argc) secs = atof(argv[++a]);
        else if (!strcmp(argv[a], "-p") && a + 1 < argc && np < 64) par[np++] = argv[++a];
        else if (!strcmp(argv[a], "-P") && a + 1 < argc && nl < 64) lpar[nl++] = argv[++a];
        else if (!strcmp(argv[a], "-i") && a + 1 < argc) { if (!(fi = fopen(argv[++a], "rb"))) { perror(argv[a]); return 2; } }
        else if (!strcmp(argv[a], "-o") && a + 1 < argc) { if (!(fo = fopen(argv[++a], "wb"))) { perror(argv[a]); return 2; } }
        else if (!strcmp(argv[a], "-m") && a + 1 < argc) mode = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-f") && a + 1 < argc) top = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-F") && a + 1 < argc) itop = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-g")) gaps = 1;
        else if (!strcmp(argv[a], "-a") && a + 1 < argc) in_off = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-x")) muxed = 1;
        else if (!strcmp(argv[a], "-n") && a + 1 < argc) nalone = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-T") && a + 1 < argc) tx_depth = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-L") && a + 1 < argc) full_lag = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-S")) smode = 1;
        else if (!strcmp(argv[a], "-q")) quiet = 1;
        else if (argv[a][0] != '-' && nf < 2) f[nf++] = argv[a];
        else { fprintf(stderr, "dspbench: bad argument %s (see the source's header)\n", argv[a]); return 2; }
    }
    if (nf < 2) { fprintf(stderr, "usage: dspbench RT.elf MODULE.{elf,bin} [options] (the source's header)\n"); return 2; }
    cf_dsp_mem = 1;
    cf_io_rd = io_rd, cf_io_wr = io_wr;
    if (strstr(f[1], ".elf")) {                      /* the symbols, and the image's bytes */
        if (elf_load(f[1], &e)) return 2;
        n = mem_peek(SLOT + 20, 4) - SLOT;
        if (n > sizeof img) { fprintf(stderr, "dspbench: %s is not a module\n", f[1]); return 2; }
        memcpy(img, mem_ptr(SLOT, 4), n);
        if (!nalone) memset(mem_ptr(SLOT, 4), 0, 0x3800);
    } else {
        FILE *b = fopen(f[1], "rb");
        if (!b) { perror(f[1]); return 2; }
        n = fread(img, 1, sizeof img, b);
        fclose(b);
        if (nalone) memcpy(mem_ptr(SLOT, 4), img, n);
    }
    if (nalone && itop) {                            /* -F with -n: the module's own instructions */
        fcyc = calloc((size_t)sym_nfuncs() + 1, sizeof *fcyc);
        icyc = calloc(0x10000, sizeof *icyc), icnt = calloc(0x10000, sizeof *icnt);
        cf_prof = prof;
    }
    if (nalone) return alone((uint32_t)(nalone > 48 ? 48 : nalone), d, secs, par, np, lpar, nl);
    if (elf_load(f[0], &e)) return 2;
    fcyc = calloc((size_t)sym_nfuncs() + 1, sizeof *fcyc);
    if (itop) icyc = calloc(0x10000, sizeof *icyc), icnt = calloc(0x10000, sizeof *icnt);
    if (top || itop) cf_prof = prof;
    cf_reset(RT, 0x70E000u);
    cpu.sr = 0x2700;
    mem_poke(0x70af0cu, 1, 4);                       /* the loader: the UART that brought the program */
    if (d != 1) ucmd(3, &d, 1, (uint64_t)(0.1 * HZ * 10));   /* (a CHECK=1 runtime checks its EMAC first) */
    ucmd(1, img, (uint32_t)n, (uint64_t)(0.12 * HZ * 10));
    loaded_t = (uint64_t)((0.16 + (double)n / 36000.0) * HZ * 10);
    for (i = 0; i < np; i++) uparam(par[i], loaded_t);
    if (mode < 0) mode = 0;
    { uint8_t m = (uint8_t)mode; ucmd(4, &m, 1, loaded_t); }
    loaded_t += (uint64_t)(0.3 * HZ * 10);           /* the parameters in, the smoothed gains settled */
    for (i = 0; i < nl; i++) uparam(strchr(lpar[i], ':') + 1, loaded_t + (uint64_t)(atof(lpar[i]) * HZ * 10));
    next_frame = FRAME;
    next_half = FRAME + FRAME / 2;
    while (cpu.t < loaded_t + (uint64_t)(secs * HZ * 10)) {
        if (!measuring && cpu.t >= loaded_t && !(frame_no & 1)) measuring = 1, frame_no = 0, rng = 1;
        link_irq();
        if (!cf_step()) { fprintf(stderr, "dspbench: halted at %08x (op %04x)\n", (unsigned)cpu.fault_pc, (unsigned)cpu.fault_op); return 1; }
        if (cpu.emac_bad) { fprintf(stderr, "dspbench: an EMAC mode the model does not cover\n"); return 1; }
    }
    if (fo) fclose(fo);
    {
        const sym_t *ex = sym_find("exc_pc"), *fl = sym_find("faults");
        uint32_t flt = fl ? mem_peek(fl->addr, 4) : 0;
        double ld = 100.0 * (1.0 - (double)idle / (secs * HZ * 10));
        if (quiet) printf("%.1f\n", ld);
        else printf("load %.1f %% of the DSP, longest gap %.0f cycles; overruns %u, underruns %u, UART bytes lost %u, faults %u%s\n", ld,
                    (double)gap[0] / 10, (unsigned)ovr, (unsigned)und, (unsigned)uovr, (unsigned)flt, ubw < ubn ? " (commands not all sent)" : "");
        if (chk >= 0) printf("  the runtime's EMAC check: %d mismatches\n", chk);
        if (smode) printf("  TX FIFO in samples: overruns %u (writes lost), underruns %u\n", (unsigned)s_ovr, (unsigned)s_und);
        if (full_lag) printf("  reads of the empty PDIR2 FIFO: %u\n", (unsigned)ghost);
        if (rp_good || rp_bad)
            printf("  status reports (FX_STATS): %u good, %u bad; the last: state %08x und %u name %.4s pool %08x"
                   " frames read %u held %u tx unov %u canary %u; the runtime's load %.1f %%\n",
                   (unsigned)rp_good, (unsigned)rp_bad, (unsigned)rp_w[1], (unsigned)rp_w[7], (const char *)&rp_w[13], (unsigned)rp_w[14],
                   (unsigned)rp_w[16], (unsigned)(rp_w[17] & 0xffffff), (unsigned)rp_w[18], (unsigned)rp_w[19],
                   rp_w[4] ? 100.0 * rp_w[3] / rp_w[4] : 0.0);
        if (flt) printf("  the last fault at %08x\n", (unsigned)mem_peek(ex->addr, 4));
        if (gaps) for (i = 0; i < 8; i++) printf("  gap %.0f cycles after the look at %08x %s (called from %08x %s) to %08x %s\n", (double)gap[i] / 10, (unsigned)gap_pc[i], sym_func_name(sym_func_at(gap_pc[i])), (unsigned)gap_ret[i], gap_ret[i] ? sym_func_name(sym_func_at(gap_ret[i])) : "-", (unsigned)gap_end[i], gap_end[i] ? sym_func_name(sym_func_at(gap_end[i])) : "-");
        for (i = 0; i < top; i++) {
            int j, best = -1;
            for (j = 0; j < sym_nfuncs(); j++) if (fcyc[j] && (best < 0 || fcyc[j] > fcyc[best])) best = j;
            if (best < 0) break;
            printf("  %5.1f %%  %s\n", 100.0 * (double)fcyc[best] / (secs * HZ * 10), sym_func_name(best));
            fcyc[best] = 0;
        }
        if (itop) top_instr(itop, secs);
        return chk > 0 || ovr || und || uovr || flt || ubw < ubn;
    }
}
