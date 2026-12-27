/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the CPU log (diagnostic, `make image LOG=1`).  Once a second one line into RAM, every
 * 10 s appended to /CPU.LOG (from the UI task, between its other work: no file access from the audio).
 *
 * Columns (shares of real time, %, one decimal):
 *   t        seconds since boot
 *   tot      the whole CPU: 100 - the free time, measured by the idle loop's passes (k2.1 rt_idle_n; a counting
 *            task before) against their count with the audio stopped (cpulog_init, at boot); kernel, DSP link, LCD,
 *            panel included
 *   app      SLOOP's render + post stage (render_cb, post_cb: the figure of the title)
 *   ui       the UI task's redraws (incl. the LCD transfer)
 *   ev p1 p2 p3 dr tx bus pfx out   the render by section (sloop_api.h SL_PR_*): sequencer, parts 1-3 (voices,
 *            engine, insert, dist, filter, mix), drums, texture, chorus + sends, dust / punch-in / dj filter,
 *            master + DC + limiter + knee
 *   v        voices sounding: parts 1-3, drums;  e  the parts' engines;  pl  playing;  pg  the open page
 *   ov un    audio overloads / underruns (totals)
 *   wb cap   the CPU guard (ui/app.c cpu_guard): the worst block of the second (render + post, % of its 1.45 ms),
 *            the voices' budget (k cycles a block) and what the voices sounding take now at their engines' costs
 *   fx       the DSP module's report (dspfx_stats)
 *   late     the panel's row reads put off until the row settled (kernel 1.56: the panel task ran late), total
 *   k hb irq the kernel's audio profile (audio_prof, kernel 1.56): k the audio task's loop without SLOOP's render +
 *            post (the block queue, the half-rate stage, interrupts landing in it), hb that half-rate stage (send
 *            ring, effect return, the half-band up to 44.1 kHz), irq the audio interrupts' bodies / how many a second
 *   hp       the heap's peak, KB (k2.1: of 1024, to size it)
 *   tk       each task's share (the scheduler's run-time stats, DM_RTSTATS): audio (render, post, the kernel's half-band and
 *            sends), app (the UI loop, redraws included), stream, IDLE (the free time), ...; k2.1: the
 *            panel scans in the tick, no task; an interrupt
 *            counts in the task it interrupted
 * A line "t ctl <control> <value> -> param <id>": a fader or knob set a parameter (-1: a level), at that time.
 * A line starting with '#' comes first and whenever what plays changes: each part's engine and sound (m muted, +ins
 * the INSERT type, +dist, +slcr the slicer), the drum kit, play / stop, the page, the punch-in effect, the texture:
 * the lines after it were measured in that state.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dspfx.h"
#include "sloop_api.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "cpulog.h"
#include "slk.h"
#include "ctl.h"

#ifdef SL_CPULOG

#define LOGF "/CPU.LOG"                  /* the card's root, as every port */
#define BUF  6144

static uint32_t cal;                     /* spins a second with nothing else running */
static char buf[BUF];
static uint32_t blen, t_last, s_last, n_lines;
static uint32_t pr_last[SL_PR_N], app_last, ui_last;
static uint32_t ui_us;
static struct audio_prof ap_last;        /* the kernel's audio profile (audio_prof) at the last line */

static void put(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (blen >= BUF - 1) return;
    va_start(ap, fmt);
    n = vsnprintf(buf + blen, BUF - blen, fmt, ap);
    va_end(ap);
    if (n > 0) blen += (uint32_t)n < BUF - blen ? (uint32_t)n : BUF - 1 - blen;
}

static void flush(void)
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
        m = (uint32_t)(((uint64_t)d * 1000u) / (el ? el : 1));
        if (m) put(" %s %u.%u", ts[i].pcTaskName, (unsigned)(m / 10), (unsigned)(m % 10));
    }
}

/* tenths of a percent of el (us) for n prof_t counts (PROF_HZ) */
static uint32_t pk(uint32_t n, uint32_t el)
{
    return (uint32_t)(((uint64_t)n * 1000000000u) / ((uint64_t)PROF_HZ * (el ? el : 1)));
}
/* (kernel 1.56) the audio task without the application: "k" the loop's own work (task - app: the half-rate stage,
 * block queue, interrupts that land in it), of which "hb" the half-rate stage; "irq" the audio interrupts'
 * bodies (anywhere) and how many a second */
static void kprof(uint32_t el)
{
    struct audio_prof a;
    uint32_t k, f, q;
    audio_prof(&a);
    k = pk((a.task - ap_last.task) - (a.app - ap_last.app), el);
    f = pk(a.fill - ap_last.fill, el);
    q = pk(a.isr - ap_last.isr, el);
    put(" | late %u | k %u.%u hb %u.%u irq %u.%u/%u", (unsigned)panel_adc_late(), (unsigned)(k / 10), (unsigned)(k % 10), (unsigned)(f / 10),
        (unsigned)(f % 10), (unsigned)(q / 10), (unsigned)(q % 10),
        (unsigned)((uint64_t)(a.isr_n - ap_last.isr_n) * 1000000u / (el ? el : 1)));
    ap_last = a;
}

/* tenths of a percent of el (us) as "12.3" */
static void pc(const char *name, uint32_t us, uint32_t el)
{
    uint32_t m = (uint32_t)(((uint64_t)us * 1000u) / (el ? el : 1));
    put(" %s%u.%u", name, (unsigned)(m / 10), (unsigned)(m % 10));
}

/* (port/plat.h sl_ep) " | eng NAME vb c ..." each engine that rendered in the second: voice-blocks and core cycles a
 * voice-block; " phys blk run out" PHYS's phases in cycles a voice-block, its modes' cache hits / misses */
static void eprof(void)
{
    static uint32_t t0[16], n0[16], ph0[SL_EP_N];
    uint32_t t[16], n[16], ph[SL_EP_N], k, sep = 0;
    sl_eprof(t, n, ph);
    for (k = 0; k < 16u; k++) {
        uint32_t dn = n[k] - n0[k], dt = t[k] - t0[k];
        if (!dn)
            continue;
        put("%s %s %u c%u", sep++ ? "" : " | eng", sl_engine_name_i((int)k), (unsigned)dn, (unsigned)(dt * 16u / dn));
        if (k == 10u) {                          /* PHYS (ENGI_PHYS) */
            put(" phys blk%u run%u out%u hit%u miss%u", (unsigned)((ph[SL_EP_BLK] - ph0[SL_EP_BLK]) * 16u / dn),
                (unsigned)((ph[SL_EP_RUN] - ph0[SL_EP_RUN]) * 16u / dn), (unsigned)((ph[SL_EP_OUT] - ph0[SL_EP_OUT]) * 16u / dn),
                (unsigned)(ph[SL_EP_HIT] - ph0[SL_EP_HIT]), (unsigned)(ph[SL_EP_MISS] - ph0[SL_EP_MISS]));
        }
    }
    memcpy(t0, t, sizeof t0), memcpy(n0, n, sizeof n0), memcpy(ph0, ph, sizeof ph0);
}

void cpulog_init(void)
{
    uint32_t a, t;
    /* (k2.1) the free spins: the idle loop's passes (rt_idle_n), no spinning task */
    vTaskDelay(pdMS_TO_TICKS(20));
    a = rt_idle_n;
    t = cpu_us();
    vTaskDelay(pdMS_TO_TICKS(300));          /* the audio not started yet: nearly all of it free */
    cal = (uint32_t)(((uint64_t)(rt_idle_n - a) * 1000000u) / (cpu_us() - t));
    t_last = cpu_us();
    s_last = rt_idle_n;
    put("=== SLOOP %s: cpu log, 1 line/s (ui/cpulog.c); free spins/s %u; loops %s (port/slk.h)\r\n",
        app_name, (unsigned)cal, slk_status);
}

void cpulog_ui(uint32_t us) { ui_us += us; }

/* what plays, as one line */
static void context(char *b, size_t n, const char *page)
{
    size_t l = 0;
    int t, k;
    for (t = 0; t < 4 && l < n; t++) {
        const char *snd;
        if (t == SL_DRUM) snd = sl_kit_name(sl_get(t, SL_P_E0));
        else snd = (k = sl_sound_pos(t)) >= 0 ? sl_sound_name(k) : "-";
        l += (size_t)snprintf(b + l, n - l, " T%d %s:%s%s", t + 1, t == SL_DRUM ? "DRUMS" : sl_engine_name(t), snd,
                              sl_get(t, SL_P_MUTE) ? " m" : "");
        if (l < n && sl_get(t, SL_P_ITYPE)) l += (size_t)snprintf(b + l, n - l, " +ins%d", sl_get(t, SL_P_ITYPE));
        if (l < n && sl_get(t, SL_P_DIST)) l += (size_t)snprintf(b + l, n - l, " +dist");
        if (l < n && sl_get(t, SL_P_SLCR)) l += (size_t)snprintf(b + l, n - l, " +slcr");
        if (l < n) l += (size_t)snprintf(b + l, n - l, " |");
    }
    if (l < n)
        snprintf(b + l, n - l, " %s pg %s punch %d tx %d", sl_playing() ? "PLAY" : "stop", page, sl_punch_on(),
                 sl_get(0, SL_GLOBAL | SL_G_TXSRC));
}

static uint32_t g_worst, g_cap;
void cpulog_guard(uint32_t worst_pct, uint32_t cap)
{
    if (worst_pct > g_worst) g_worst = worst_pct;
    g_cap = cap;
}

void cpulog_poll(uint32_t app_us, const char *page)
{
    uint32_t now = cpu_us(), el = now - t_last, sp, pr[SL_PR_N], k, fr;
    static const char *const NM[SL_PR_N] = {"ev", "p1", "p2", "p3", "dr", "tx", "bus", "pfx", "out"};
    char fx[200];
    if (el < 1000000u) {
        static char prev[240];
        static uint32_t ct;
        char c[240];
        if (uptime_ms() - ct < 200u) return;     /* (5 times a second: the check costs little) */
        ct = uptime_ms();
        context(c, sizeof c, page);              /* a change shows within 0.2 s, before the line that measured it */
        if (strcmp(c, prev)) {
            memcpy(prev, c, sizeof prev);
            put("%5u.%u #%s\r\n", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 100 % 10), c);
        }
        return;
    }
    sp = rt_idle_n - s_last;
    fr = cal ? (uint32_t)(((uint64_t)sp * 1000000u) / el * 1000u / cal) : 0;   /* free, 0.1 % */
    if (fr > 1000u) fr = 1000u;
    put("%5u tot%u.%u", (unsigned)(uptime_ms() / 1000), (unsigned)((1000u - fr) / 10), (unsigned)((1000u - fr) % 10));
    pc("app", app_us - app_last, el);
    pc("ui", ui_us - ui_last, el);
    put(" |");
    sl_prof(pr);
    for (k = 0; k < SL_PR_N; k++) pc(NM[k], pr[k] - pr_last[k], el);
    put(" | v%d/%d/%d/%d e %s/%s/%s pl%d pg %s | ov%u un%u |", sl_voices(0), sl_voices(1), sl_voices(2),
        sl_voices(3), sl_engine_name(0), sl_engine_name(1), sl_engine_name(2), sl_playing(), page,
        (unsigned)audio_overloads, (unsigned)audio_underruns);
    put(" wb%u cap%uk/%uk |", (unsigned)g_worst, (unsigned)(g_cap / 1000u), (unsigned)(sl_vcost_now() / 1000u));
    g_worst = 0;
    dspfx_stats(fx, sizeof fx);
    put("%s", fx);
    eprof();
    kprof(el);
    put(" | hp%u", (unsigned)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10));   /* (k2.1) the heap's peak, KB */
    tasks(el);
    put("\r\n");
    memcpy(pr_last, pr, sizeof pr);
    app_last = app_us;
    ui_last = ui_us;
    t_last = now;
    s_last = rt_idle_n;
    if (++n_lines % 10u == 0) flush();
}

void cpulog_flush(void) { flush(); }

/* a control set a parameter: its own line, with the time (to tell a hand from a wrong reading) */
void cpulog_ctl(int ctl, int v, int id)
{
    char n[12];
    put("%5u.%02u ctl %s %d -> param %d\r\n", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 10 % 100),
        ctl_name(ctl, n, sizeof n), v, id);
}

#else
void cpulog_init(void) {}
void cpulog_ui(uint32_t us) { (void)us; }
void cpulog_poll(uint32_t app_us, const char *page) { (void)app_us; (void)page; }
void cpulog_guard(uint32_t worst_pct, uint32_t cap) { (void)worst_pct; (void)cap; }
void cpulog_flush(void) {}
void cpulog_ctl(int ctl, int v, int id) { (void)ctl; (void)v; (void)id; }
#endif
