/* PADLOOP: the CPU log (diagnostic, `make image LOG=1`), ECHOFIELD's (ui/cpulog.c) with this engine's columns.
 * Once a second one line into RAM, every 10 s appended to /CPU.LOG (the card's root; from the UI task: no file
 * access from the audio); at power off the rest.  The kernel's own log is /KERNEL.LOG.
 *
 * Columns:
 *   t        seconds since boot
 *   tot      the whole CPU, %: 100 - the free time (the idle loop's passes, k2.1 rt_idle_n, against their count at
 *            boot with the audio not started)
 *   app      PADLOOP's render + post, % of real time;  a w  the guard's mean / worst block (%)
 *   v        voices sounding / max (! some shed);  ov un  audio overloads / underruns (kernel totals)
 *   eng      the engine's time by section, % of real time (pl_stats cyc, prof_t counts): cmd (commands, the
 *            clock, the sequencer), vox (the voices), fx (the bus effects, the mix, the send), inp (the input's
 *            monitor), post (capture, looper, metronome, master); vb voice blocks a second, ln SDRAM lines a second
 *            staged by the voices, kill voices taken by the limit or the guard (total)
 *   in       the codec's input (kernel 1.59): on, interrupts a second, PDIR1 overruns, frames lost (totals); the
 *            monitor's ring: w the last window's worst slack (frames), lag the frames in it at the last read, cut
 *            reads without their frames, mv moves (totals)
 *   pk       the last second's peaks, 32767 = full scale: b1 b2 dr the buses, mx the mix, o the output, in the input
 *   pool     free memory, KB;  stk  the kernel stack's, the audio and app tasks' most bytes (k2.1, LOG)
 *   fx ...   the DSP's report (kernel dspfx_stats);  k hb irq  the kernel's audio task, its half-rate stage,
 *            the interrupts;  hp  the heap's peak, KB (k2.1: of 1024, to size it);  tk  each task's share (the
 *            scheduler's run-time stats)
 * A line starting with '#' comes first and whenever what plays changes; '!' lines are events (takes, loads).
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dspfx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "cpulog.h"
#include "disk.h"

#ifdef PL_CPULOG

#define LOGF "/CPU.LOG"
#define BUF  6144

static uint32_t cal;
static char buf[BUF];
static uint32_t blen, t_last, s_last, n_lines, app_last, irq_last;
static struct audio_prof ap_last;
static pl_stats_t st_last;
static pl_strm_stats_t ss_last;
static take_stats_t tk_last;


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

void cpulog_flush(void);
static void room(uint32_t need) { if (blen + need > BUF) cpulog_flush(); }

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

static uint32_t tenths(uint32_t part, uint32_t whole)
{
    while (part > 4000000u || whole > 4000000u) part >>= 1, whole >>= 1;
    return whole ? part * 1000u / whole : 0;
}
static void pc(const char *name, uint32_t t)
{
    put(" %s%u.%u", name, (unsigned)(t / 10), (unsigned)(t % 10));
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
        m = tenths(d, el);
        if (m) pc(ts[i].pcTaskName, m);
    }
}

static void kprof(uint32_t elp, uint32_t el)
{
    struct audio_prof a;
    audio_prof(&a);
    put(" | k");
    pc("", tenths((a.task - ap_last.task) - (a.app - ap_last.app), elp));
    put(" hb");
    pc("", tenths(a.fill - ap_last.fill, elp));
    put(" irq");
    pc("", tenths(a.isr - ap_last.isr, elp));
    put("/%u", (unsigned)((a.isr_n - ap_last.isr_n) * 1000u / (el / 1000u ? el / 1000u : 1u)));
    ap_last = a;
}

void cpulog_init(void)
{
    uint32_t a, t;
    /* (k2.1) the free spins: the idle loop's passes (rt_idle_n), no spinning task */
    vTaskDelay(pdMS_TO_TICKS(20));
    a = rt_idle_n;
    t = cpu_us();
    vTaskDelay(pdMS_TO_TICKS(300));
    cal = (rt_idle_n - a) * 10u / ((cpu_us() - t) / 100000u ? (cpu_us() - t) / 100000u : 1u);
    t_last = cpu_us();
    s_last = rt_idle_n;
    pl_stats(&st_last);
    put("=== %s, kernel %s: cpu log, 1 line/s (ui/cpulog.c); free spins/s %u\r\n", app_name, KERNEL_VERSION,
        (unsigned)cal);
}

void cpulog_context(const char *c)
{
    static char prev[200];
    if (!strcmp(c, prev)) return;
    snprintf(prev, sizeof prev, "%s", c);
    room(300);
    put("%5u.%u # %s\r\n", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 100 % 10), c);
}

void cpulog_event(const char *c)
{
    room(300);
    put("%5u.%u ! %s\r\n", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 100 % 10), c);
}

void cpulog_poll(const struct cpulog_app *s)
{
    uint32_t now = cpu_us(), el = now - t_last, sp, fr, elp, k;
    pl_stats_t st;
    char fx[240];
    if (el < 1000000u) return;
    room(1200);                           /* (whole lines: the card written early rather than a line cut) */
    elp = el / 8u * (PROF_HZ / 125000u);   /* el (us) in prof counts */
    pl_stats(&st);
    sp = rt_idle_n - s_last;
    fr = cal ? tenths(sp, cal / 1000u * (el / 1000u)) : 0;
    if (fr > 1000u) fr = 1000u;
    put("%5u", (unsigned)(uptime_ms() / 1000));
    pc("tot", 1000u - fr);
    pc("app", tenths(s->app_us - app_last, el));
    put(" a%u w%u | v%u/%u%s ov%u un%u | eng", (unsigned)s->ld_mean, (unsigned)s->ld_worst, (unsigned)s->voices,
        (unsigned)s->max_voices, s->shed ? "!" : "", (unsigned)audio_overloads, (unsigned)audio_underruns);
    {
        static const char *const nm[5] = { "cmd", "vox", "fx", "inp", "post" };
        for (k = 0; k < 5; k++) pc(nm[k], tenths(st.cyc[k] - st_last.cyc[k], elp));
    }
    put(" vb%u ln%u kill%u", (unsigned)((st.voice_blocks - st_last.voice_blocks) * 1000u / (el / 1000u)),
        (unsigned)((st.stage_lines - st_last.stage_lines) * 1000u / (el / 1000u)), (unsigned)st.shed_kills);
    put(" pf%u hit%u", (unsigned)(st.pf_plans - st_last.pf_plans), (unsigned)(st.pf_hits - st_last.pf_hits));
    {                                     /* the streams: the engine's side, the reader's (disk task), the takes' writer */
        pl_strm_stats_t ss;
        take_stats_t tk;
        pl_strm_stats(&ss);
        take_stats(&tk);
        put(" | ss req%u busy%u wait%u under%u rd%u kB%u dir%u bnc%u err%u us%u max%u act%u/%u",
            (unsigned)(st.ss_reqs - st_last.ss_reqs), (unsigned)(st.ss_busy - st_last.ss_busy),
            (unsigned)(st.ss_wait - st_last.ss_wait), (unsigned)(st.ss_under - st_last.ss_under),
            (unsigned)(ss.reads - ss_last.reads), (unsigned)(ss.kbytes - ss_last.kbytes),
            (unsigned)(ss.direct - ss_last.direct), (unsigned)(ss.bounced - ss_last.bounced), (unsigned)ss.errors,
            (unsigned)(ss.reads - ss_last.reads ? (ss.rd_us - ss_last.rd_us) / (ss.reads - ss_last.reads) : 0),
            (unsigned)ss.max_us, (unsigned)ss.active, (unsigned)ss.peak);
        if (take_on() || tk.writes != tk_last.writes)
            put(" | tk wr%u us%u max%u lost%u", (unsigned)(tk.writes - tk_last.writes),
                (unsigned)(tk.writes - tk_last.writes ? (tk.wr_us - tk_last.wr_us) / (tk.writes - tk_last.writes) : 0),
                (unsigned)tk.max_us, (unsigned)pl_rec_lost());
        ss_last = ss;
        tk_last = tk;
    }
    put(" | in%u %u/s ov%u lost%u w%d lag%d cut%u mv%u", (unsigned)s->in_on,
        (unsigned)((audio_input_irqs - irq_last) * 1000u / (el / 1000u)), (unsigned)audio_input_over,
        (unsigned)audio_input_lost, (int)st.in_worst, (int)st.in_lag, (unsigned)st.in_cuts, (unsigned)st.in_moves);
    put(" | pk b1%d b2%d dr%d mx%d o%d in%d | pool%u", (int)st.pk_bus[0], (int)st.pk_bus[1], (int)st.pk_bus[2],
        (int)st.pk_mix, (int)st.pk_out, (int)st.pk_in, (unsigned)(s->pool_free >> 10));
    {   /* (k2.1) the stacks, the most bytes each used: the kernel's (rt_kstack: the tick and the panel's scan in
         * it, the idle loop, the level-6 handlers; of RT_KSTACK), the audio and app tasks' */
        uint32_t u[3];
        kernel_stacks(u);
        put(" | stk k%u aud%u app%u", (unsigned)u[0], (unsigned)u[1], (unsigned)u[2]);
    }
    dspfx_stats(fx, sizeof fx);
    put("%s", fx);
    kprof(elp, el);
    put(" | hp%u", (unsigned)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10));   /* (k2.1) the heap's peak, KB */
    tasks(el);
    put("\r\n");
    app_last = s->app_us;
    irq_last = audio_input_irqs;
    t_last = now;
    s_last = rt_idle_n;
    st_last = st;
    if (++n_lines % 10u == 0) cpulog_flush();
}

#else
void cpulog_init(void) {}
void cpulog_context(const char *c) { (void)c; }
void cpulog_event(const char *c) { (void)c; }
void cpulog_poll(const struct cpulog_app *s) { (void)s; }
void cpulog_flush(void) {}
#endif
