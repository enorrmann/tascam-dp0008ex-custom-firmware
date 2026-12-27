/* SPDX-License-Identifier: MIT
 * LOOPER: the CPU log (diagnostic, `make image LOG=1`), PADLOOP's (ui/cpulog.c) with this engine's columns.  Once a
 * second one line into RAM, every 10 s appended to /CPU.LOG (the card's root; from the UI task: no file access from the
 * audio); at power off the rest.
 *
 *   t        seconds since boot
 *   tot      the whole CPU, %: 100 - the free time (the idle loop's passes against their count at boot, no audio yet)
 *   app      render + post, % of real time;  a w  the last 200 ms's mean / worst block (%)
 *   ov un    audio overloads / underruns (frames; kernel totals)
 *   run      the transport: bar.beat of the cycle's bars, the track recording (r), armed (a)
 *   sp       spans mixed a block (hundredths)
 *   rd wr    the card's blocks (32 KB): how many, mean us, the longest ever us; err: failed (total)
 *   left     the least a stream had ahead of it since the last line, ms (- none);  under  spans not read in time;
 *            late  takes given up (the card behind): totals
 *   prep save  the last take file's making, the last SONG.BIN, ms
 *   grow       the longest step of a take's file growing, ms / its runs on the card
 *   sd         the card's clock, MHz: 35 High Speed; 17 = not taken, or dropped after an error
 *   tx de k  the output: FIFO under / overruns, DMA errors, DMA restarts (totals)
 *   in       the codec's input: interrupts a second, dead: 0 it works (audio.h audio_input_dead) / times it was taken down and up,
 *            col its collapses, tw ra twin frames, frames at both rails seen, fe passes with a word out of frame, rs PDIR1 resyncs (totals), PDIR1 overruns, frames lost, cut mj the monitor's cuts and moves (totals);
 *            off  output frame heard - input frame, dev its drift (1/64 frame);  pk A B, 32767 = full scale
 *   o        the output's peak;  m  the output muted (GPIO_OUT bit 7: 1 = no sound whatever o says)
 *   pool     free memory, KB;  stk  the kernel stack's, the audio and app tasks' most bytes
 *   fx ...   the DSP's report (kernel dspfx_stats);  k irq  the kernel's audio task, the interrupts;  hp  the heap's
 *            peak, KB;  tk  each task's share
 * '#' lines: what plays, when it changes;  '!' lines: events. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "board.h"
#include "audio.h"
#include "dspfx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "mempool.h"
#include "ff.h"
#include "lp.h"
#include "disk.h"
#include "cpulog.h"

#ifdef LP_CPULOG

#define LOGF "/CPU.LOG"
#define BUF  6144
static uint32_t cal;
static char buf[BUF];
static uint32_t blen, t_last, s_last, n_lines, app_last, irq_last, sp_last, bl_last;
static struct audio_prof ap_last;
static disk_stats_t d_last;

static void vput(const char *fmt, va_list ap)
{
    int n;
    if (blen >= BUF - 1) return;
    n = vsnprintf(buf + blen, BUF - blen, fmt, ap);
    if (n > 0) blen += (uint32_t)n < BUF - blen ? (uint32_t)n : BUF - 1 - blen;
}
static void put(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vput(fmt, ap);
    va_end(ap);
}

void cpulog_flush(void)
{
    FIL f;
    UINT w;
    if (!blen || !fs_mounted()) return;
    if (f_open(&f, LOGF, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        f_write(&f, buf, blen, &w);
        f_close(&f);
    }
    blen = 0;
}
static void room(uint32_t need) { if (blen + need > BUF) cpulog_flush(); }

static uint32_t tenths(uint32_t part, uint32_t whole)
{
    while (part > 4000000u || whole > 4000000u) part >>= 1, whole >>= 1;
    return whole ? part * 1000u / whole : 0;
}
static void pc(const char *name, uint32_t t) { put(" %s%u.%u", name, (unsigned)(t / 10), (unsigned)(t % 10)); }

#define NT 16
static TaskStatus_t ts[NT];
static struct { TaskHandle_t h; uint32_t rt; } tprev[NT];
static void tasks(uint32_t el)
{
    UBaseType_t n = uxTaskGetSystemState(ts, NT, NULL), i, j;
    put(" | tk");
    for (i = 0; i < n; i++) {
        uint32_t d = ts[i].ulRunTimeCounter, m;
        for (j = 0; j < NT; j++)
            if (tprev[j].h == ts[i].xHandle) { d -= tprev[j].rt; break; }
        if (j == NT)
            for (j = 0; j < NT; j++)
                if (!tprev[j].h) { tprev[j].h = ts[i].xHandle; break; }
        if (j < NT) tprev[j].rt = ts[i].ulRunTimeCounter;
        m = tenths(d, el);
        if (m) pc(ts[i].pcTaskName, m);
    }
}

void cpulog_init(void)
{
    uint32_t a, t;
    vTaskDelay(pdMS_TO_TICKS(20));
    a = rt_idle_n;
    t = cpu_us();
    vTaskDelay(pdMS_TO_TICKS(300));
    cal = (rt_idle_n - a) * 10u / ((cpu_us() - t) / 100000u ? (cpu_us() - t) / 100000u : 1u);
    t_last = cpu_us();
    s_last = rt_idle_n;
    put("=== %s, kernel %s: cpu log, 1 line/s (ui/cpulog.c); free spins/s %u; %u blocks\r\n", app_name,
        KERNEL_VERSION, (unsigned)cal, (unsigned)lp_e.mem_n);
}

static void stamp(char c) { room(300); put("%5u.%u %c ", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 100 % 10), c); }
void cpulog_context(const char *c)
{
    static char prev[260];
    if (!strcmp(c, prev)) return;
    snprintf(prev, sizeof prev, "%s", c);
    stamp('#');
    put("%s\r\n", c);
}
void cpulog_event(const char *fmt, ...)
{
    va_list ap;
    stamp('!');
    va_start(ap, fmt);
    vput(fmt, ap);
    va_end(ap);
    put("\r\n");
}

/* what can be heard as a cut, as it happens (the UI looks a few times a tenth of a second): a loop's block not there (its
 * tracks), the output's FIFO empty, the render behind, a take given up, the codec set up again, the card's slowest answer to
 * the loops since the last line */
static void cuts(void)
{
    static uint32_t un, ur, ov, la, cs, first = 1;
    uint32_t u = lp_e.under, r = audio_underruns, o = audio_overloads, l = lp_e.late, c = audio_codec_sets;
    if (!first && (u != un || r != ur || o != ov || l != la || c != cs))
        cpulog_event("CUT: loops late %u (tracks %02x), output empty %u, render behind %u, takes %u, codec set %u; %d.%u, blocks free %u",
            (unsigned)(u - un), (unsigned)lp_e.under_tr, (unsigned)(r - ur), (unsigned)(o - ov), (unsigned)(l - la), (unsigned)(c - cs),
            (int)lp_e.bar + 1, (unsigned)lp_e.beat + 1u, (unsigned)lp_e.mem_free);
    if (u != un) lp_e.under_tr = 0;
    un = u, ur = r, ov = o, la = l, cs = c, first = 0;
}

static uint32_t each(uint32_t us, uint32_t n) { return n ? us / n : 0; }
void cpulog_poll(uint32_t app_us, uint32_t mean, uint32_t worst)
{
    uint32_t now = cpu_us(), el = now - t_last, fr, elp, bl;
    disk_stats_t d;
    struct audio_prof a;
    char fx[240];
    cuts();
    if (el < 1000000u) return;
    room(1000);
    elp = el / 8u * (PROF_HZ / 125000u);
    disk_stats(&d);
    fr = cal ? tenths(rt_idle_n - s_last, cal / 1000u * (el / 1000u)) : 0;
    if (fr > 1000u) fr = 1000u;
    put("%5u", (unsigned)(uptime_ms() / 1000));
    pc("tot", 1000u - fr);
    pc("app", tenths(app_us - app_last, el));
    put(" a%u w%u ov%u un%u", (unsigned)mean, (unsigned)worst, (unsigned)audio_overloads, (unsigned)audio_underruns);
    if (lp_e.run) put(" | run%d.%u/%u", (int)lp_e.bar + 1, (unsigned)lp_e.beat + 1u, (unsigned)lp_e.cyc_bars);
    else put(" | stop");
    put(" r%d a%d", (int)lp_e.rec + 1, (int)lp_e.armed + 1);
    bl = lp_e.blocks - bl_last;
    put(" sp%u", (unsigned)(bl ? (lp_e.spans - sp_last) * 100u / bl : 0));
    put(" | rd%u us%u max%u wr%u us%u max%u err%u", (unsigned)(d.rd_n - d_last.rd_n), (unsigned)each(d.rd_us - d_last.rd_us, d.rd_n - d_last.rd_n),
        (unsigned)d.rd_max, (unsigned)(d.wr_n - d_last.wr_n), (unsigned)each(d.wr_us - d_last.wr_us, d.wr_n - d_last.wr_n), (unsigned)d.wr_max,
        (unsigned)d.err);
    if (lp_e.min_left == 0x7fffffff) put(" left-");
    else put(" left%d", (int)(lp_e.min_left / 441 * 10));
    lp_e.min_left = 0x7fffffff;
    {
        uint32_t i, w = 0, n = 0;       /* loops whole in memory, of all; blocks nobody has */
        for (i = 0; i < LP_TR; i++) if (lp_t[i].st == LP_LOOP) n++, w += lp_t[i].p->res;
        put(" mem%u/%u,%u", (unsigned)w, (unsigned)n, (unsigned)lp_e.mem_free);
    }
    put(" under%u late%u prep%u grow%u/%u save%u sd%d", (unsigned)lp_e.under, (unsigned)lp_e.late, (unsigned)d.prep_ms, (unsigned)d.grow_ms,
        (unsigned)d.runs, (unsigned)d.save_ms, sdh_hs_on() ? 35 : 17);
    put(" | tx%u de%u k%u | in %u/s dead%u/%u col%u tw%u ra%u fe%u rs%u ov%u lost%u cut%u mj%u off%d dev%d pk%d,%d o%d m%u", (unsigned)audio_txerr, (unsigned)audio_dmaerr, (unsigned)audio_kicks, (unsigned)((audio_input_irqs - irq_last) * 1000u / (el / 1000u)),
        (unsigned)audio_input_dead, (unsigned)audio_codec_sets, (unsigned)audio_codec_collapses, (unsigned)audio_input_twins, (unsigned)audio_input_rails,
        (unsigned)audio_input_frm, (unsigned)audio_input_resync,
        (unsigned)audio_input_over, (unsigned)audio_input_lost, (unsigned)lp_e.mon_cuts, (unsigned)lp_e.mon_jumps, (int)lp_e.in_off, (int)lp_e.in_dev,
        (int)lp_e.in_pk[0], (int)lp_e.in_pk[1], (int)lp_e.out_pk,
        (unsigned)!!(GPIO_OUT & AUDIO_MUTE_BIT));
    lp_e.in_pk[0] = lp_e.in_pk[1] = lp_e.out_pk = 0;
    {
        uint32_t u[3];
        kernel_stacks(u);
        put(" | pool%u stk k%u aud%u app%u", (unsigned)(pool_free_bytes() >> 10), (unsigned)u[0], (unsigned)u[1], (unsigned)u[2]);
    }
    dspfx_stats(fx, sizeof fx);
    put("%s", fx);
    audio_prof(&a);
    put(" | k");
    pc("", tenths((a.task - ap_last.task) - (a.app - ap_last.app), elp));
    put(" irq");
    pc("", tenths(a.isr - ap_last.isr, elp));
    put("/%u | hp%u", (unsigned)((a.isr_n - ap_last.isr_n) * 1000u / (el / 1000u)),
        (unsigned)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10));
    tasks(el);
    put("\r\n");
    ap_last = a;
    d_last = d;
    app_last = app_us;
    irq_last = audio_input_irqs;
    sp_last = lp_e.spans;
    bl_last = lp_e.blocks;
    t_last = now;
    s_last = rt_idle_n;
    if (++n_lines % 10u == 0) cpulog_flush();
}

#else
void cpulog_init(void) {}
void cpulog_context(const char *c) { (void)c; }
void cpulog_event(const char *fmt, ...) { (void)fmt; }
void cpulog_poll(uint32_t app_us, uint32_t mean, uint32_t worst) { (void)app_us, (void)mean, (void)worst; }
void cpulog_flush(void) {}
#endif
