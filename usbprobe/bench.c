/* SPDX-License-Identifier: MIT
 * usbprobe: the emulator's calibration (README.md "Calibration"). Micro-benchmarks run on the chip and in the
 * emulator (emu/) with the same code; the two /USBPROBE/EMUCAL.TXT are compared by tools/calcmp.py
 * (emu/tools/chipcal.sh runs the emulator's side).
 *
 * The CPU tests (tools/genbench.py) are timed with TIMER0 (bus / 8 = 16 CPU cycles a count) with interrupts off,
 * each the best of 3 runs, the empty loop taken off: tenths of a cycle an operation. The system tests (QSPI to the
 * LCD, SD reads, the timers' and the audio clock's rates, the boot time) run as the kernel normally does, in us.
 * Lines: "name value unit # what"; calcmp.py compares the values of the names both files have.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "bench.h"

struct bt { const char *name; void (*fn)(uint32_t, void *); uint16_t ops; uint8_t buf; const char *what; };
struct bblk { const char *name; void (*fn)(void); const char *end; uint16_t n; const char *what; };
#include "bench_tab.h"

#define ITERS 256u
#define AUD_BLK 128u                         /* audio.c: frames a DMA block */

static uint32_t sram_buf[512] __attribute__((section(".sram.data.bench"), aligned(16)));
static uint16_t sram_code[600] __attribute__((section(".sram.data.benchcode"), aligned(16)));

/* until the LCD queue is out, without sleeping (the time to the us) */
static void lcd_wait_spin(void)
{
    uint32_t u0 = cpu_us();
    while (lcd_busy() && cpu_us() - u0 < 50000u)
        ;
}

static uint32_t best_ticks(void (*fn)(uint32_t, void *), uint32_t it, void *p)
{
    uint32_t best = 0xFFFFFFFFu, r;
    for (r = 0; r < 3; r++) {
        uint16_t a, b;
        fn(1, p);
        a = TCN0;
        fn(it, p);
        b = TCN0;
        if ((uint16_t)(b - a) < best)
            best = (uint16_t)(b - a);
    }
    return best;
}
static uint32_t best_blk(void (*fn)(void), uint32_t calls)
{
    uint32_t best = 0xFFFFFFFFu, r, i;
    for (r = 0; r < 3; r++) {
        uint16_t a, b;
        fn();
        a = TCN0;
        for (i = 0; i < calls; i++)
            fn();
        b = TCN0;
        if ((uint16_t)(b - a) < best)
            best = (uint16_t)(b - a);
    }
    return best;
}

/* tenths of a cycle: ticks * 160 / ops, rounded, signed */
static int32_t dcyc(int32_t ticks, uint32_t ops)
{
    int32_t v = ticks * 160;
    return v >= 0 ? (v + (int32_t)ops / 2) / (int32_t)ops : -((-v + (int32_t)ops / 2) / (int32_t)ops);
}

static void put_dc(bench_out_fn out, const char *name, int32_t dc, const char *what)
{
    char s[160];
    int32_t a = dc < 0 ? -dc : dc;
    snprintf(s, sizeof s, "%-14s %s%d.%d cyc # %s", name, dc < 0 ? "-" : "", (int)(a / 10), (int)(a % 10), what);
    out(s);
}
static void put_n(bench_out_fn out, const char *name, uint32_t v, const char *unit, const char *what)
{
    char s[160];
    snprintf(s, sizeof s, "%-14s %u %s # %s", name, (unsigned)v, unit, what);
    out(s);
}

static uint8_t sdb[64 * 512] __attribute__((aligned(16)));

/* sd_read of 1, 8, 64 blocks (FAT volume start, read only); tag: "" before the CPU tests, "_after" after them */
static void sd_tests(bench_out_fn out, const char *tag)
{
    static const uint16_t NB[3] = {1, 8, 64}, REP[3] = {32, 8, 4};
    uint32_t lba = fs_volbase(), k;
    char name[24];
    for (k = 0; k < 3; k++) {
        uint32_t u0, tot = 0, err = 0, r;
        for (r = 0; r < REP[k]; r++) {
            u0 = cpu_us();
            err += sd_read(lba + r * NB[k], NB[k], sdb) != 0;
            tot += cpu_us() - u0;
        }
        snprintf(name, sizeof name, "sd_read_%u%s", (unsigned)NB[k], tag);
        put_n(out, name, tot / REP[k], "us", err ? "sd_read of that many blocks (ERRORS)" : "sd_read of that many blocks, one call");
    }
}

/* interrupts off, cpu_us() misses the tick (it clamps, a span across one reads 0): TIMER0 instead, free-running at
 * bus/8 = 8.75 MHz, 16 bits (7.4 ms); in us */
static inline uint32_t tcn_now(void) { return TCN0; }
static inline uint32_t tcn_us(uint32_t t0) { return (((TCN0 - t0) & 0xFFFFu) * 4u + 17u) / 35u; }

/* the kernel's memcpy/memset/memcmp (movem by lines since 1.57) against byte loops: every offset 0-15 of both
 * ends and lengths 0-80; returns the failures */
static uint32_t libc_check(uint8_t *b)
{
    uint8_t *src = b, *dst = b + 256, *ref = b + 512;
    uint32_t so, d0, n, k, bad = 0;
    for (k = 0; k < 256; k++)
        src[k] = (uint8_t)(k * 37u + 11u);
    for (so = 0; so < 16; so++)
        for (d0 = 0; d0 < 16; d0++)
            for (n = 0; n <= 80; n++) {
                for (k = 0; k < 128; k++)
                    dst[k] = ref[k] = 0xA5;
                memcpy(dst + d0, src + so, n);
                for (k = 0; k < n; k++)
                    ref[d0 + k] = src[so + k];
                for (k = 0; k < 128; k++)
                    if (dst[k] != ref[k]) { bad++; break; }
                if ((memcmp(dst + d0, src + so, n) != 0) || (n && (dst[d0 + n - 1] ^= 1, memcmp(dst + d0, src + so, n) == 0)))
                    bad++;
                memset(dst + d0, (int)n, n);
                for (k = 0; k < 128; k++)
                    if (dst[k] != (k >= d0 && k < d0 + n ? (uint8_t)n : ref[k] ^ (uint8_t)(n && k == d0 + n - 1))) { bad++; break; }
            }
    return bad;
}

/* best of 3, us, over 1 KB in SDRAM, interrupts off (TIMER0) */
static void libc_times(bench_out_fn out, uint8_t *b)
{
    static const struct { const char *name; int op, so, d0; const char *what; } L[] = {
        {"memcpy_1k_us", 0, 0, 0, "memcpy 1 KB SDRAM to SDRAM, both on a line (byte loop before 1.57 aligned: longs)"},
        {"memcpy_1k_a4_us", 0, 4, 8, "memcpy 1 KB, both long-aligned, off the line"},
        {"memcpy_1k_odd_us", 0, 1, 2, "memcpy 1 KB, source odd, destination even (bytes)"},
        {"memset_1k_us", 1, 0, 4, "memset 1 KB SDRAM, long-aligned"},
        {"memcmp_1k_us", 2, 0, 0, "memcmp of 1 KB equal, SDRAM, long-aligned"},
    };
    uint32_t i, r, u0, best;
    for (i = 0; i < sizeof L / sizeof L[0]; i++) {
        best = 0xFFFFFFFFu;
        for (r = 0; r < 3; r++) {
            uint32_t sr;
            if (L[i].op == 2)
                memcpy(b + 16384, b, 2048);              /* equal, whatever the tests before wrote */
            sr = irq_disable();
            u0 = tcn_now();
            if (L[i].op == 0) memcpy(b + 8192 + L[i].d0, b + L[i].so, 1024);
            else if (L[i].op == 1) memset(b + L[i].d0, r, 1024);
            else (void)memcmp(b + 4, b + 16384 + 4, 1024);
            u0 = tcn_us(u0);
            irq_restore(sr);
            if (u0 < best) best = u0;
        }
        put_n(out, L[i].name, best, "us", L[i].what);
    }
}

/* ---- DMA memory to memory (UM ch. 14), channel 2 (free: the UART goes by interrupt since 1.57). The DMA reaches the
 * SDRAM and SRAM1, not SRAM0. Started by software, polled to DONE here (the bench); sizes 0 long, 3 line. ---- */
#define BDMA 2
static uint8_t dma_sram1[2048] __attribute__((section(".sram1.bss"), aligned(16)));

static uint32_t dma_run(void *dst, const void *src, uint32_t n, int ss, int ds, int bwc, uint32_t *bad)
{
    uint32_t u0, spin = 0;
    uint8_t st;
    DCR_DMA(BDMA) = 0;
    DSR_DMA(BDMA) = DSR_DONE;
    SAR_DMA(BDMA) = (uint32_t)src;
    DAR_DMA(BDMA) = (uint32_t)dst;
    BCR_DMA(BDMA) = (MPARK & MPARK_BCR24BIT) ? n : n << 16;
    u0 = tcn_now();
    DCR_DMA(BDMA) = DCR_BWC(bwc) | DCR_SINC | DCR_SSIZE(ss) | DCR_DINC | DCR_DSIZE(ds) | DCR_START;
    while (!((st = DSR_DMA(BDMA)) & DSR_DONE))
        if (++spin > 1000000u) { *bad |= 1; break; }
    u0 = tcn_us(u0);
    if (st & (DSR_BES | DSR_BED)) *bad |= 2;
    DSR_DMA(BDMA) = DSR_DONE;
    DCR_DMA(BDMA) = 0;
    return u0;
}

/* the SDRAM loop a CPU runs while a DMA copy goes on (us for 1000 loads): the bus it loses */
__attribute__((noinline)) static uint32_t cpu_during(const volatile uint32_t *p, int dma_on, int bwc, void *dst, const void *src)
{
    uint32_t u0, i, acc = 0;
    if (dma_on) {
        DCR_DMA(BDMA) = 0;
        DSR_DMA(BDMA) = DSR_DONE;
        SAR_DMA(BDMA) = (uint32_t)src;
        DAR_DMA(BDMA) = (uint32_t)dst;
        BCR_DMA(BDMA) = (MPARK & MPARK_BCR24BIT) ? 32768u : 32768u << 16;   /* 32 KB SDRAM to SDRAM, lines: outlasts the loop */
        DCR_DMA(BDMA) = DCR_BWC(bwc) | DCR_SINC | DCR_SSIZE(3) | DCR_DINC | DCR_DSIZE(3) | DCR_START;
    }
    u0 = tcn_now();
    for (i = 0; i < 1000; i++)
        acc += p[i & 255];
    u0 = tcn_us(u0);
    if (dma_on) {
        for (i = 0; i < 2000000u && !(DSR_DMA(BDMA) & DSR_DONE); i++) ;
        DSR_DMA(BDMA) = DSR_DONE;
        DCR_DMA(BDMA) = 0;
    }
    __asm volatile ("" : : "d"(acc));
    return u0;
}

static void dma_tests(bench_out_fn out, uint8_t *b)
{
    static const struct { const char *name; int dir, ss, ds, bwc; const char *what; } D[] = {
        {"dma_rd_l_us", 0, 0, 0, 0, "DMA 1 KB SDRAM to SRAM1, long transfers"},
        {"dma_rd_line_us", 0, 3, 3, 0, "DMA 1 KB SDRAM to SRAM1, line transfers (16 B)"},
        {"dma_rd_ls_us", 0, 3, 0, 0, "DMA 1 KB SDRAM to SRAM1, source lines, destination longs"},
        {"dma_wr_l_us", 1, 0, 0, 0, "DMA 1 KB SRAM1 to SDRAM, long transfers"},
        {"dma_wr_line_us", 1, 3, 3, 0, "DMA 1 KB SRAM1 to SDRAM, line transfers"},
        {"dma_cp_l_us", 2, 0, 0, 0, "DMA 1 KB SDRAM to SDRAM, long transfers"},
        {"dma_cp_line_us", 2, 3, 3, 0, "DMA 1 KB SDRAM to SDRAM, line transfers"},
        {"dma_rd_line_bwc1_us", 0, 3, 3, 1, "DMA 1 KB SDRAM to SRAM1, lines, BWC 001 (yields to the core: dma_copy's)"},
        {"dma_cp_line_bwc1_us", 2, 3, 3, 1, "DMA 1 KB SDRAM to SDRAM, lines, BWC 001"},
        {"dma_cp_l_bwc1_us", 2, 0, 0, 1, "DMA 1 KB SDRAM to SDRAM, longs, BWC 001"},
        {"cpu_rd_us", 3, 0, 0, 0, "memcpy 1 KB SDRAM to SRAM1 (the CPU, movem lines)"},
        {"cpu_wr_us", 4, 0, 0, 0, "memcpy 1 KB SRAM1 to SDRAM (the CPU, movem lines)"},
    };
    uint32_t i, r, t, best, bad = 0, sr, k;
    uint8_t *sd = b + 32768, *sd2 = b + 65536;    /* (sd2 + 8292 < b + 131072: the copies below stay apart) */
    for (k = 0; k < 1024; k++)
        sd[k] = (uint8_t)(k * 13u + 5u);
    for (i = 0; i < sizeof D / sizeof D[0]; i++) {
        best = 0xFFFFFFFFu;
        for (r = 0; r < 3; r++) {
            sr = irq_disable();
            if (D[i].dir == 0) t = dma_run(dma_sram1, sd, 1024, D[i].ss, D[i].ds, D[i].bwc, &bad);
            else if (D[i].dir == 1) t = dma_run(sd2, dma_sram1, 1024, D[i].ss, D[i].ds, D[i].bwc, &bad);
            else if (D[i].dir == 2) t = dma_run(sd2, sd, 1024, D[i].ss, D[i].ds, D[i].bwc, &bad);
            else {
                uint32_t u0 = tcn_now();
                if (D[i].dir == 3) memcpy(dma_sram1, sd, 1024); else memcpy(sd2, dma_sram1, 1024);
                t = tcn_us(u0);
            }
            irq_restore(sr);
            if (t < best) best = t;
        }
        if (D[i].dir == 0 && memcmp(dma_sram1, sd, 1024)) bad |= 4;
        if (D[i].dir == 2 && memcmp(sd2, sd, 1024)) bad |= 8;
        put_n(out, D[i].name, best, "us", D[i].what);
    }
    put_n(out, "dma_bad", bad, "flags", "1 timeout, 2 bus error, 4 SRAM1 copy differs, 8 SDRAM copy differs (must be 0)");
    sr = irq_disable();
    t = cpu_during((const volatile uint32_t *)b, 0, 0, 0, 0);
    r = cpu_during((const volatile uint32_t *)b, 1, 0, b + 131072, b + 262144);
    best = cpu_during((const volatile uint32_t *)b, 1, 1, b + 131072, b + 262144);
    irq_restore(sr);
    put_n(out, "cpu_sdram_idle_us", t, "us", "1000 SDRAM loads by the CPU, the DMA idle");
    {                                                /* the kernel's dma_copy (dmacopy.c): queue, interrupt, pieces */
        uint32_t tk[4], u0, u1, u2, bad2 = 0, i2, e0 = dma_copy_errors(), j0 = dma_copy_jobs;
        for (k = 0; k < 2048; k++)
            dma_sram1[k] = 0;
        for (k = 0; k < 4096; k++)
            sd[k] = (uint8_t)(k * 7u + 1u);
        u0 = cpu_us();
        tk[0] = dma_copy(dma_sram1, sd, 2048);                  /* lines, SDRAM to SRAM1 */
        tk[1] = dma_copy(sd2, sd, 4092);                        /* longs, SDRAM to SDRAM */
        tk[2] = dma_copy(b + 131072, b + 262144, 0x18000);      /* 96 KB: two pieces of 0xFFF0 and the rest */
        tk[3] = dma_copy(sd2 + 8192, dma_sram1 + 1, 100);       /* odd: the CPU, ticket 0 */
        u1 = cpu_us();
        for (i2 = 0; i2 < 4; i2++)
            bad2 |= dma_copy_wait(tk[i2]) ? 1u : 0u;
        u2 = cpu_us();
        if (memcmp(dma_sram1, sd, 2048)) bad2 |= 2;
        if (memcmp(sd2, sd, 4092)) bad2 |= 4;
        if (memcmp(b + 131072, b + 262144, 0x18000)) bad2 |= 8;
        if (tk[3] != 0 || tk[0] == 0 || tk[2] == 0) bad2 |= 16;
        if (dma_copy_errors() != e0) bad2 |= 32;
        if (dma_copy_jobs - j0 != 3) bad2 |= 64;
        put_n(out, "dmacopy_bad", bad2, "flags", "kernel dma_copy: 1 wait, 2/4/8 a copy differs, 16 tickets, 32 bus errors, 64 jobs (must be 0)");
        put_n(out, "dmacopy_queue_us", u1 - u0, "us", "the CPU queueing 4 copies (102 KB): what dma_copy costs the caller");
        put_n(out, "dmacopy_total_us", u2 - u0, "us", "until all are in place (interrupts on, DMA_SHARE)");
        u0 = cpu_us();                               /* the same 96 KB, DMA_FAST (BWC 000) */
        bad2 = dma_copy_wait(dma_copy_ex(b + 131072, b + 262144, 0x18000, DMA_FAST)) ? 1u : 0u;
        u1 = cpu_us();
        if (memcmp(b + 131072, b + 262144, 0x18000)) bad2 |= 8;
        put_n(out, "dmacopy_fast_96k_us", u1 - u0, "us", "dma_copy_ex 96 KB SDRAM to SDRAM, DMA_FAST, to the end");
        put_n(out, "dmacopy_fast_bad", bad2, "flags", "1 wait, 8 the copy differs (must be 0)");
    }
    put_n(out, "cpu_sdram_dma_us", r, "us", "the same while a DMA copies SDRAM to SDRAM by lines, BWC 000 (the DMA first)");
    put_n(out, "cpu_sdram_dma_bwc1_us", best, "us", "the same, BWC 001 (the core first: MPARK park on core)");
}

void bench_run(void *sdram, uint32_t boot_ms, bench_out_fn out)
{
    uint32_t sr, i, base;
    void *bufs[6];
    char line[96];

    bufs[0] = sram_buf;
    bufs[1] = sram_buf;
    bufs[2] = (void *)(((uint32_t)sdram + 15u) & ~15u);   /* line-aligned: the movem tests (the buffer has slack) */
    bufs[3] = (void *)&TCN0;
    bufs[4] = (void *)&GPIO_READ;
    bufs[5] = (void *)&GPIO_OUT;
    snprintf(line, sizeof line, "# usbprobe calibration: PLLCR %08x, boot %u ms", (unsigned)PLLCR, (unsigned)boot_ms);
    out(line);
    put_n(out, "boot_ms", boot_ms, "ms", "uptime when the app starts (kernel boot, SD init, mount)");

    sd_tests(out, "");
    put_n(out, "libc_bad", libc_check(bufs[2]), "fails", "memcpy/memset/memcmp against byte loops, offsets 0-15 x 0-15, lengths 0-80 (must be 0)");
    libc_times(out, bufs[2]);
    dma_tests(out, bufs[2]);

    /* ---- the CPU, interrupts off ---- */
    memcpy(sram_code, (const void *)BB[2].fn, (uint32_t)(BB[2].end - (const char *)BB[2].fn));
    sr = irq_disable();
    base = best_ticks(BT[0].fn, ITERS, 0);
    {
        static int32_t res[sizeof BT / sizeof BT[0]];
        static int32_t bres[sizeof BB / sizeof BB[0]];
        for (i = 1; i < sizeof BT / sizeof BT[0]; i++)
            res[i] = (int32_t)best_ticks(BT[i].fn, ITERS, bufs[BT[i].buf]) - (int32_t)base;
        bres[0] = (int32_t)best_blk(BB[0].fn, 8);
        bres[1] = (int32_t)best_blk(BB[1].fn, 4);
        bres[2] = (int32_t)best_blk((void (*)(void))(void *)sram_code, 64);
        irq_restore(sr);
        put_dc(out, BT[0].name, dcyc((int32_t)base, ITERS), BT[0].what);
        for (i = 1; i < sizeof BT / sizeof BT[0]; i++)
            put_dc(out, BT[i].name, dcyc(res[i], ITERS * BT[i].ops), BT[i].what);
        put_dc(out, BB[0].name, dcyc(bres[0], 8u * BB[0].n), BB[0].what);
        put_dc(out, BB[1].name, dcyc(bres[1], 4u * BB[1].n), BB[1].what);
        put_dc(out, "blk16k_line", dcyc(bres[1], 4u * BB[1].n / 8u), "the same, cycles a 16-byte line");
        put_dc(out, BB[2].name, dcyc(bres[2], 64u * BB[2].n), BB[2].what);
    }

    sd_tests(out, "_after");

    /* ---- the system, as the kernel runs ---- */
    {
        uint32_t u0, u1, best = 0xFFFFFFFFu, r;
        uint32_t best2 = 0xFFFFFFFFu, q0, qi = 0;
        for (r = 0; r < 4; r++) {                    /* every chunk changed: the CPU in lcd_flush, then the glass */
            uint32_t k;
            lcd_wait();
            for (k = 0; k < sizeof lcd_fb; k++)
                ((uint8_t *)lcd_fb)[k] ^= 0xFF;
            q0 = qspi_irqs;
            u0 = cpu_us();
            lcd_flush();
            u1 = cpu_us();
            lcd_wait_spin();
            if (u1 - u0 < best)
                best = u1 - u0;
            if (cpu_us() - u0 < best2)
                best2 = cpu_us() - u0, qi = qspi_irqs - q0;
        }
        put_n(out, "lcd_flush_full_us", best, "us", "lcd_flush, every chunk changed: the CPU (compare, copy, queue)");
        put_n(out, "lcd_frame_async_us", best2, "us", "the same until the last byte is out (QSPI interrupt, 1960 us polled before)");
        put_n(out, "lcd_frame_irqs", qi, "irqs", "QSPI interrupts for that frame");
        best = 0xFFFFFFFFu;
        for (r = 0; r < 4; r++) {
            u0 = cpu_us();
            lcd_flush();
            u1 = cpu_us();
            if (u1 - u0 < best)
                best = u1 - u0;
        }
        put_n(out, "lcd_flush_same_us", best, "us", "lcd_flush with nothing changed (the compare: 649 us before, a byte memcmp)");
    }
    {
        /* TIMER0 counts in 50 ms of cpu_us (TIMER1 + the tick): 8750 a ms when both run from the bus clock;
         * the audio DMA blocks in 1 s of cpu_us: the audio clock against the CPU's */
        uint32_t u0 = cpu_us(), acc = 0, polls = 0, a0, f0;
        uint16_t last = TCN0, t;
        while (cpu_us() - u0 < 50000u) {
            t = TCN0;
            acc += (uint16_t)(t - last);
            last = t;
            polls++;
        }
        put_n(out, "tcn0_per_ms", acc / 50u, "counts", "TIMER0 counts a ms of cpu_us (8750 expected)");
        put_n(out, "poll_per_ms", polls / 50u, "loops", "that loop's passes a ms (cpu_us + TCN0 reads)");
        a0 = audio_irqs;
        f0 = audio_frames();
        u0 = cpu_us();
        delay_ms(1000);
        {
            uint32_t us = cpu_us() - u0, ai = audio_irqs - a0, fr = audio_frames() - f0;
            uint32_t ms = us / 1000u;                /* no 64-bit division in the kernel */
            put_n(out, "audio_blk_hz", ai * AUD_BLK * 1000u / ms, "Hz",
                  "audio DMA blocks x 128 frames a second of cpu_us (44100 expected)");
            put_n(out, "audio_frames_s", fr * 1000u / ms, "frames", "audio_frames a second (the render rate)");
        }
    }
}
