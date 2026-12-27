/*
 * CPU log (diagnostic): once a second one line with the CPU share of every
 * task (FreeRTOS run-time stats on cpu_us; interrupt time counts for the
 * task it interrupted), the audio render load, the voices and the stream
 * counters of that second.  Every 10 s the new lines are appended to
 * /CPU.LOG on the card, by this task itself: it runs at the audio's
 * priority, so it still gets the CPU when lower tasks (UI, stream) starve.
 *
 * Columns:
 *   t        seconds since boot
 *   aN%      audio render time / block time; oN = audio overruns (total)
 *   vN       engine voices
 *   name%..  CPU share per task in that second (IDLE = free CPU)
 *   rN KK    card reads, KB read
 *   rd cv    ms spent reading the card / converting into the rings (wall time:
 *            includes the audio task interrupting); cf = frames converted
 *   mx       longest read (ms, since the last line)
 *   sl       streamed sub-blocks on the per-frame path (slow)
 *   un bz    underruns, voices without a free stream slot
 *   rq ac lo streamed voices started, slots active, lowest ring level (frames)
 *   ff er    fast-seek maps that failed (total), read errors; sk = reads that
 *            had to jump (start off the head, loop wrap); dr = reads straight
 *            into the ring (16-bit, no conversion pass); pf = voice prefetch
 *            on (1) / off (0), its errors (total); env1/env0 = envelopes on/off
 *   ui       where (h home, t tracker, s sample settings), panel events
 *            handled, screen redraws in that second;
 *            drw = ms drawing (incl. LCD), lcd = ms in lcd_flush, pg = LCD
 *            pages sent (of 8 per redraw), ctl = ms in faders/LEDs/meters,
 *            sav = ms in the autosave check (kit + pattern hash)
 *   fx       DSP effect (dspfx.c, last status report of the runtime): up/DOWN,
 *            module, d = rate divider, m = mode (0 run 1 mute 2 thru),
 *            st = reports received, L = DSP load %, mx = longest frame (us,
 *            budget 22.7), ov / un = DSP input overruns / output underruns
 *            (64-frame windows, total), in / out = peaks (16-bit), c = commands
 *            ok / bad, ld = loads ok / failed, f = faults, pool = bytes of
 *            effect memory, stl = input stalls, x = last exception
 *            (format@pc), rx = status bytes / bad reports
 *   snd      send interrupts, frames sent as zeros (ring empty), frames
 *            dropped (ring full), late interrupts (IIS2 TX under/overrun),
 *            return resyncs, lat = wet latency (frames)
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "app.h"
#include "audio.h"
#include "dspfx.h"
#include "sstream.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "semphr.h"

#ifdef DM_TEST                              /* (k1.61) the task states (configUSE_TRACE_FACILITY): test builds only */
#define NT       16
#define BUF      8192

static TaskStatus_t ta[NT], tb[NT];
static char buf[BUF];
static uint32_t blen;
static struct sstream_stats prev;
static SemaphoreHandle_t mtx;             /* buf: the task and cpulog_flush (UI) */
static uint32_t ev0, dr0, dw0, ct0, sv0, lus0, lpg0;

static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void put(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (blen >= BUF - 2) return;
    va_start(ap, fmt);
    n = vsnprintf(buf + blen, BUF - blen, fmt, ap);
    va_end(ap);
    if (n > 0) blen += (uint32_t)n;
    if (blen > BUF - 1) blen = BUF - 1;
}

static void flush(void)
{
    FIL f;
    UINT bw;
    if (!blen) return;
    if (!sys_storage_ok()) { blen = 0; return; }        /* USB mode: dropped */
    if (f_open(&f, "/CPU.LOG", FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        f_write(&f, buf, blen, &bw);
        f_close(&f);
    }
    blen = 0;
}

static void line(uint32_t el)
{
    struct sstream_stats s = ss_stats;
    int pfon = engine_prefetch_state(0);
    uint32_t n, i, j, lo = 0xffffffff;
    int act = 0;
    put("%5u a%u%% o%u v%d |", (unsigned)(uptime_ms() / 1000), (unsigned)audio_load_pct(),
        (unsigned)audio_overruns(), engine_voices());
    n = uxTaskGetSystemState(tb, NT, NULL);
    for (i = 0; i < n; i++) {
        uint32_t before = 0, d;
        for (j = 0; j < NT; j++)
            if (ta[j].xHandle == tb[i].xHandle) before = ta[j].ulRunTimeCounter;
        d = tb[i].ulRunTimeCounter - before;
        put(" %.6s%u", tb[i].pcTaskName, (unsigned)(d / (el / 100 ? el / 100 : 1)));
    }
    memcpy(ta, tb, sizeof ta);
    for (i = 0; i < SS_COUNT; i++)
        if (dm_streams[i].state == SS_RUN) {
            uint32_t h = dm_streams[i].wr - dm_streams[i].rd;
            act++;
            if (h < lo) lo = h;
        }
    put(" | r%u %uK rd%u cv%u cf%u mx%u sl%u un%u bz%u rq%u ac%d lo%d ff%u er%u sk%u dr%u pf%d env%d",
        (unsigned)(s.reads - prev.reads), (unsigned)(s.kbytes - prev.kbytes),
        (unsigned)((s.rd_us - prev.rd_us) / 1000), (unsigned)((s.cv_us - prev.cv_us) / 1000),
        (unsigned)(s.conv_frames - prev.conv_frames),
        (unsigned)(s.max_us / 1000), (unsigned)(s.slow - prev.slow),
        (unsigned)(s.underruns - prev.underruns), (unsigned)(s.busy - prev.busy),
        (unsigned)(s.reqs - prev.reqs), act, act ? (int)lo : -1,
        (unsigned)s.fs_fail, (unsigned)(s.errors - prev.errors), (unsigned)(s.seeks - prev.seeks),
        (unsigned)(s.direct - prev.direct), pfon, engine_env_on());
    {
        uint32_t lus, lpg, lfl;
        lcd_stats(&lus, &lpg, &lfl);
        char fx[200];
        dspfx_stats(fx, sizeof fx);
        put("%s", fx);
        put(" | hp%u", (unsigned)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10));   /* (k2.1) heap peak, KB */
        put(" | ui %c ev%u dr%u drw%u lcd%u pg%u ctl%u sav%u\r\n", "hts"[app_where < 3 ? app_where : 0],
            (unsigned)(app_events - ev0), (unsigned)(app_draws - dr0),
            (unsigned)((app_draw_us - dw0) / 1000), (unsigned)((lus - lus0) / 1000),
            (unsigned)(lpg - lpg0), (unsigned)((app_ctl_us - ct0) / 1000),
            (unsigned)((app_save_us - sv0) / 1000));
        lus0 = lus;
        lpg0 = lpg;
    }
    ev0 = app_events;
    dr0 = app_draws;
    dw0 = app_draw_us;
    ct0 = app_ctl_us;
    sv0 = app_save_us;
    ss_stats.max_us = 0;
    prev = s;
}

static void cpulog_task(void *arg)
{
    uint32_t t0, k = 0;
    TickType_t wake = xTaskGetTickCount();
    (void)arg;
    uxTaskGetSystemState(ta, NT, NULL);
    t0 = cpu_us();
    put("=== %s k%s: cpu log, 1 line/s (see app/ui/cpulog.c)\r\n", app_name, KERNEL_VERSION);
    for (;;) {
        uint32_t now;
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
        now = cpu_us();
        xSemaphoreTake(mtx, portMAX_DELAY);
        line(now - t0);
        if (++k % 10 == 0) flush();
        xSemaphoreGive(mtx);
        t0 = now;
    }
}

#endif /* DM_TEST */

/* UI, before the card may leave (system menu / USB): the lines so far */
void cpulog_flush(void)
{
#ifdef DM_TEST                              /* measurements: test build only */
    if (!mtx) return;
    xSemaphoreTake(mtx, portMAX_DELAY);
    flush();
    xSemaphoreGive(mtx);
#endif
}

void cpulog_start(void)
{
#ifdef DM_TEST                              /* measurements: test build only (no /CPU.LOG) */
    mtx = xSemaphoreCreateMutex();
    xTaskCreate(cpulog_task, "cpulog", 1024, NULL, 6, NULL);
#endif
}

