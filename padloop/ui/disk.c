/* PADLOOP: the disk task (disk.h).  Priority 5: above the UI (2), below audio (6), like the drum machine's stream
 * task (app/ui/strmtask.c).  A stream read first, unless the take's ring is half full; idle, it sleeps until a kick
 * or 2 ms (a stream ring holds ~370 ms of stereo at its pitch, a take's ring ~3 s); (k2.1) with no stream running
 * and no take, until a kick only (a stream's request, take_open, the hold's end). */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "pl.h"
#include "sfile.h"
#include "wav.h"
#include "disk.h"

static TaskHandle_t task_h;
static volatile uint8_t hold, busy;
static uint8_t tbuf[WOUT_BUF] KBSS16;
static struct {
    wout_t w;
    int16_t *ring;
    uint32_t cap, max, done, final, fb;
    volatile uint8_t on, fin, keep;
    volatile int result;
    uint8_t stereo;
} tk;
static take_stats_t ts;

void disk_kick(void) { if (task_h) xTaskNotifyGive(task_h); }

/* ring frames [tk.done, tk.done + n) to the file */
static void put_frames(uint32_t n)
{
    uint32_t ch = tk.stereo ? 2u : 1u, t0 = cpu_us(), us, w0 = tk.w.pos;
    while (n) {
        uint32_t s = tk.done & (tk.cap - 1u), k = tk.cap - s < n ? tk.cap - s : n;
        wout_le16(&tk.w, tk.ring + s * ch, k * ch);
        tk.done += k;
        n -= k;
    }
    pl_rec_done(tk.done);
    if (tk.w.pos != w0) {                 /* a cluster went to the card */
        us = cpu_us() - t0;
        ts.writes++;
        ts.wr_us += us;
        if (us > ts.max_us) ts.max_us = us;
    }
}

/* one cluster's worth when it is there, or the end */
static int take_step(void)
{
    uint32_t have = pl_rec_frames() - tk.done, need = (WOUT_BUF - tk.w.n) / tk.fb;
    uint8_t h[44];
    if (tk.fin) {
        if (tk.final > tk.done) put_frames(tk.final - tk.done);
        wav_header(h, tk.final, tk.stereo);
        tk.result = wout_close(&tk.w, h, 44, tk.keep);
        ts.lost = pl_rec_lost();
        tk.fin = 0;
        tk.on = 0;
        return 1;
    }
    if (have < need) return 0;
    put_frames(need);
    return 1;
}

static void task(void *arg)
{
    (void)arg;
    for (;;) {
        int did = 0;
        busy = 1;                         /* (before hold: disk_hold waits for it) */
        if (!hold) {
            if (tk.on && (tk.fin || pl_rec_frames() - tk.done > tk.cap / 2u)) did = take_step();
            if (!did) did = pl_strm_service();
            if (!did && tk.on) did = take_step();
        }
        busy = 0;
        if (!did) ulTaskNotifyTake(pdTRUE, (tk.on || pl_strm_active()) ? 2 : portMAX_DELAY);
    }
}

void disk_start(void)
{
    if (task_h) return;
    pl_strm_kick(disk_kick);
    xTaskCreate(task, "disk", 1024, NULL, 5, &task_h);
}

void disk_hold(int on)
{
    hold = (uint8_t)(on != 0);
    pl_strm_hold(on);
    if (on)
        while (busy || pl_strm_busy()) delay_ms(1);
    else
        disk_kick();                      /* (a request made while held: the task may be asleep) */
}

int take_open(const char *path, int16_t *ring, uint32_t ring_frames, uint32_t max, int stereo)
{
    uint8_t h[44];
    if (tk.on) return -1;
    memset(&tk, 0, sizeof tk);
    tk.stereo = (uint8_t)(stereo != 0);
    tk.fb = tk.stereo ? 4u : 2u;
    if (wout_open(&tk.w, path, 44 + max * tk.fb, tbuf)) return -1;
    wav_header(h, max, stereo);
    wout_put(&tk.w, h, 44);               /* (the header in the first write: its sizes set at the end) */
    tk.ring = ring;
    tk.cap = ring_frames;
    tk.max = max;
    __asm volatile("" ::: "memory");
    tk.on = 1;
    disk_kick();                          /* (asleep with nothing to do: its 2 ms polling back) */
    return 0;
}

int take_close(uint32_t frames, int keep)
{
    uint32_t k;
    if (!tk.on) return -1;
    tk.final = frames;
    tk.keep = (uint8_t)(keep != 0);
    tk.fin = 1;
    disk_kick();
    for (k = 0; tk.on && k < 5000; k++) delay_ms(2);
    return tk.on ? -1 : tk.result;
}

int take_on(void) { return tk.on; }
void take_stats(take_stats_t *s) { *s = ts; }
