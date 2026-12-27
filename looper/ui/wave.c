/* SPDX-License-Identifier: MIT
 * LOOPER: the kernel's sample editor (seditui.h) on what a track's loop is made from (edits[t]): the imported WAV or the take,
 * read from the card.  It only moves edits[t]'s numbers; MAKE (import.c do_render) makes the loop from them. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "seditui.h"
#include "lp.h"
#include "disk.h"
#include "import.h"
#include "cpulog.h"

#define EBLK 2048u                        /* frames of a block read: 8 KB.  Six of them: the end, the start, what is before it, and the outline's */
#define ENB  6u
static void (*hush_)(int on);
static void sound(se_ring_t *r)
{
    if (r) {
        hush_(1);
        lp_preview_ring(r);
        return;
    }
    lp_preview_ring(0);
    while (lp_previewing()) delay_ms(2);
    hush_(0);
}

int wave_edit(int t, int *changed, int (*idle)(void), void (*key)(const struct panel_event *e), void (*hush)(int on))
{
    static take_rd_t rd;
    edit_t *e = &edits[t];
    se_par_t p = { e->a, e->b, e->bars, e->exact ? e->join : 5, e->gain, 0 }, was;
    sedit_host_t h;
    char f[48], name[16];
    uint32_t *mem = (uint32_t *)pool_alloc(ENB * EBLK * 4u);
    int r = SEDIT_NOMEM;
    *changed = 0;
    if (!mem) return r;
    edit_path(f, sizeof f, t, e);
    snprintf(name, sizeof name, "T%d %s", t + 1, e->name);
    memset(&h, 0, sizeof h);
    h.src.get = take_get, h.src.ctx = &rd, h.src.frames = e->frames, h.src.rate = e->rate;
    h.name = name, h.done = "MAKE";
    h.out_rate = LP_SR;
    h.bpm10 = song.bpm10, h.beats = song.beats, h.name10 = e->name10;
    h.idle = idle, h.play = sound, h.key = key;
    hush_ = hush;
    was = p;
    r = SEDIT_GONE;
    if (!take_open(&rd, f, mem, EBLK, ENB)) {
        r = sedit_screen(&h, &p);
        sf_close(rd.f);
    }
    pool_free(mem);
    cpulog_event("editor T%d %d: %u fr %d..%d %u bars join%u g%d | read %ums auto %ums f%d conf%u low%d dry%u", t + 1, r, (unsigned)e->frames, (int)p.a,
                 (int)p.b, p.bars, p.join, p.gain, (unsigned)sedit_stats.scan_ms, (unsigned)sedit_stats.auto_ms, sedit_stats.found,
                 (unsigned)sedit_stats.conf, (int)sedit_stats.low, (unsigned)sedit_stats.dry);
    if (p.a != was.a || p.b != was.b || p.bars != was.bars || p.join != was.join || p.gain != was.gain) {
        uint32_t bpm = se_bpm10(e->rate, song.beats, p.bars, (uint32_t)(p.b - p.a));
        *changed = 1;
        e->a = p.a, e->b = p.b, e->bars = p.bars, e->join = p.join, e->gain = p.gain;
        e->exact = 1;
        if (e->fit == FIT_CUT && bpm >= SE_BPM_MIN && bpm <= SE_BPM_MAX) e->fit = FIT_REPITCH;   /* (a loop now: not a sound alone in its bar) */
    }
    return r;
}
