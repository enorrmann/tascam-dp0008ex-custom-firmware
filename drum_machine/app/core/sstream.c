/* Streamed samples: the stream slots and the service that fills them (see sstream.h). */
#include <string.h>
#include "sstream.h"
#include "dmio.h"
#include "wav.h"
#include "engine.h"

struct dm_stream dm_streams[SS_COUNT] DM_FAST_DATA;   /* SRAM: the render path reads them */
struct sstream_stats ss_stats;

#define RING_SAMPLES (SS_RING_BYTES / 2 + SS_GUARD * 2)  /* int16 per ring incl. the guard */
#define BUF_BYTES    (SS_RB + 16)                     /* one read + carry + word alignment */

static int16_t *rings;
static uint8_t *buf;
static volatile int hold, busy, task_on;

int sstream_rings(void)
{
    int i;
    if (rings) return 0;
    rings = (int16_t *)dm_alloc((uint32_t)SS_COUNT * RING_SAMPLES * 2 + BUF_BYTES);
    if (!rings) return -1;
    buf = (uint8_t *)(rings + (uint32_t)SS_COUNT * RING_SAMPLES);
    for (i = 0; i < SS_COUNT; i++) {
        dm_streams[i].ring = rings + (uint32_t)i * RING_SAMPLES;
        dm_streams[i].state = SS_FREE;
    }
    return 0;
}

uint32_t sstream_ring_bytes(void)
{
    return rings ? (uint32_t)SS_COUNT * RING_SAMPLES * 2 + BUF_BYTES : 0;
}

/* called when the last streamed sample was dropped: every slot is FREE then
 * (sstream_forget), and no sample can start a streamed voice */
void sstream_rings_free(void)
{
    int i;
    if (!rings) return;
    for (i = 0; i < SS_COUNT; i++) dm_streams[i].ring = 0;
    dm_free(rings);
    rings = 0;
    buf = 0;
}

void sstream_set_task(int on) { task_on = on; }
void (*sstream_kick)(void);
int sstream_active(void) { return ss_stats.active; }

void sstream_forget(const struct sample *s)
{
    int i, n, tries = 0;
    for (;;) {
        n = 0;
        for (i = 0; i < SS_COUNT; i++) {
            struct dm_stream *d = &dm_streams[i];
            if (d->state == SS_FREE || d->smp != s) continue;
            if (d->state == SS_STOP && !task_on) d->state = SS_FREE;   /* PC: nobody else */
            else n++;
        }
        if (!n || ++tries > 2000) return;
        dm_sleep_ms(1);
    }
}

void sstream_hold(int on)
{
    hold = on;
    if (on)
        while (busy) dm_sleep_ms(1);
}

/* File bytes -> int16, the common formats a word (4 bytes) at a time: the
 * byte-by-byte wav_convert cost ~260 cycles per value from SDRAM (1.17
 * CPU.LOG: 3 stereo 24-bit loops = 770 ms of conversion per second).
 * Same results as wav_convert (the upper 16 bits, no rounding).  The first
 * frames go one by one until src is word aligned.  In SRAM, built -O2. */
#if defined(__mcoldfire__)                              /* big endian: one load */
#define LDW(p) (*(const uint32_t *)(const void *)(p))
#else
#define LDW(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
#endif
#define BSWAP16X2(w) ((((w) & 0x00ff00ffu) << 8) | (((w) >> 8) & 0x00ff00ffu))

DM_FAST_CODE static void conv(const uint8_t *src, uint32_t n, const struct wav_info *wi, int16_t *dst, int ch)
{
    const uint8_t *w;
    int k = 0;
    if (wi->is_float || (wi->bits != 16 && wi->bits != 24) || wi->channels != (unsigned)ch) {
        wav_convert(src, n, wi, dst, ch);
        return;
    }
    while (n && ((uintptr_t)src & 3) && k++ < 4) {      /* to a word boundary */
        wav_convert(src, 1, wi, dst, ch);
        src += wi->block;
        dst += ch;
        n--;
    }
    if ((uintptr_t)src & 3) { wav_convert(src, n, wi, dst, ch); return; }
    w = src;
    if (wi->bits == 16) {                               /* 1 word = 1 stereo / 2 mono frames */
        uint32_t m = ch == 2 ? n : n / 2;
        for (; m; m--) {
            uint32_t x = LDW(w), y = BSWAP16X2(x);
            w += 4;
            dst[0] = (int16_t)(y >> 16);
            dst[1] = (int16_t)y;
            dst += 2;
        }
        if (ch == 1 && (n & 1)) wav_convert(w, 1, wi, dst, 1);
        return;
    }
    {                                                   /* 24-bit: 3 words = 4 values */
        uint32_t m = (ch == 2 ? n / 2 : n / 4), r = n - m * (4 / ch);
        for (; m; m--) {
            uint32_t a = LDW(w), b = LDW(w + 4), c = LDW(w + 8);
            w += 12;
            dst[0] = (int16_t)(((a >> 8) & 0xff) << 8 | ((a >> 16) & 0xff));
            dst[1] = (int16_t)(((b >> 16) & 0xff) << 8 | (b >> 24));
            dst[2] = (int16_t)((c >> 24) << 8 | (b & 0xff));
            dst[3] = (int16_t)((c & 0xff) << 8 | ((c >> 8) & 0xff));
            dst += 4;
        }
        if (r) wav_convert(w, r, wi, dst, ch);
    }
}

/* frames converted into the ring at k = wr .. wr+n-1, guard kept equal */
static void put_frames(struct dm_stream *d, const uint8_t *src, uint32_t n, const struct wav_info *wi, int ch)
{
    uint32_t rf = d->mask + 1, idx = d->wr & d->mask, first = n;
    if (first > rf - idx) first = rf - idx;
    conv(src, first, wi, d->ring + idx * ch, ch);
    if (n > first)
        conv(src + first * wi->block, n - first, wi, d->ring, ch);
    ss_stats.conv_frames += n;
    /* the ring's first SS_GUARD frames again after its end */
    if (idx < SS_GUARD) {
        uint32_t e = idx + first < SS_GUARD ? idx + first : SS_GUARD;
        memcpy(d->ring + (rf + idx) * ch, d->ring + idx * ch, (e - idx) * ch * 2);
    }
    if (n > first) {
        uint32_t e = n - first < SS_GUARD ? n - first : SS_GUARD;
        memcpy(d->ring + rf * ch, d->ring, e * ch * 2);
    }
}

/* frames one read can bring (a whole read plus the carried bytes) */
static uint32_t read_frames(const struct sample *s)
{
    return (SS_RB + 8) / s->src_block + 1;
}

/* One card read for slot d: SS_RB bytes at an SS_RB boundary of the file
 * (= a FAT cluster: one command, whole sectors straight from the card,
 * nothing read twice).  A frame cut at the end of the read is kept in
 * d->carry and completed by the next read.  After a jump (start, loop
 * wrap) the read starts at the boundary before the frame wanted. */
static void fill(struct dm_stream *d)
{
    const struct sample *s = d->smp;
    struct wav_info wi;
    uint32_t lim = d->loop ? d->le : d->end, n, a, skip = 0, len, end_byte, t0, us, o, avail, used;
    int got, ch = s->channels;
    const uint8_t *p;

    if (d->fpos >= lim) {
        if (!d->loop) { d->eof = 1; return; }
        d->fpos = d->ls;
        d->seek = 1;
    }
    if (d->seek && d->fpos < s->loaded) {             /* loop back into the head: from memory */
        uint32_t rf = d->mask + 1, k;
        n = (lim < s->loaded ? lim : s->loaded) - d->fpos;
        if (n > rf - (d->wr - d->rd)) n = rf - (d->wr - d->rd);
        for (k = 0; k < n; ) {
            uint32_t idx = (d->wr + k) & d->mask, m = n - k;
            if (m > rf - idx) m = rf - idx;
            memcpy(d->ring + idx * ch, s->data + (d->fpos + k) * ch, m * ch * 2);
            if (idx < SS_GUARD) {
                uint32_t e = idx + m < SS_GUARD ? idx + m : SS_GUARD;
                memcpy(d->ring + (rf + idx) * ch, d->ring + idx * ch, (e - idx) * ch * 2);
            }
            k += m;
        }
        ss_stats.head_frames += n;
        if (d->fpos + n == s->loaded && s->head_end && s->loaded < lim) {
            d->next_off = s->head_end;                /* and on from the card, no jump */
            d->carry_n = s->hcarry_n;
            memcpy(d->carry, s->hcarry, s->hcarry_n);
            d->seek = 0;
        }
        __asm volatile ("" ::: "memory");
        d->wr += n;
        d->fpos += n;
        return;
    }
    memset(&wi, 0, sizeof wi);
    wi.channels = s->src_channels;
    wi.bits = s->src_bits;
    wi.is_float = s->src_float;
    wi.block = s->src_block;
    end_byte = s->data_off + lim * wi.block;
    if (d->seek) {
        uint32_t byte = s->data_off + d->fpos * wi.block;
        a = byte & ~(uint32_t)(SS_RB - 1);
        skip = byte - a;
        d->carry_n = 0;
        ss_stats.seeks++;
    } else {
        a = d->next_off;
    }
    len = SS_RB;
    if (a + len > end_byte) len = (end_byte - a + 511) & ~511u;   /* not past the region */
    if (wi.bits == 16 && !wi.is_float && wi.channels == (unsigned)ch && !skip && !d->carry_n) {
        /* 16-bit: the card writes the samples into the ring in CPU order
         * (bytes swapped by the SD receive loop): no buffer, no conversion */
        uint32_t rf = d->mask + 1, idx = d->wr & d->mask, nf = len / wi.block;
        int16_t *dst = d->ring + idx * ch;
        if (idx + nf <= rf && nf <= rf - (d->wr - d->rd) && !((uintptr_t)dst & 3)) {
            t0 = dm_us();
            got = s->sf ? dmf_read_le16(s->sf, a, dst, len) : -1;
            us = dm_us() - t0;
            if (got == (int)len) {
                if (us > ss_stats.max_us && us < 10000000) ss_stats.max_us = us;
                if (us < 10000000) ss_stats.rd_us += us;
                ss_stats.reads++;
                ss_stats.direct++;
                ss_stats.kbytes += len >> 10;
                n = nf;
                if (n > lim - d->fpos) n = lim - d->fpos;
                if (idx < SS_GUARD) {                 /* guard = the ring's first frames */
                    uint32_t e = idx + nf < SS_GUARD ? idx + nf : SS_GUARD;
                    memcpy(d->ring + (rf + idx) * ch, d->ring + idx * ch, (e - idx) * ch * 2);
                }
                ss_stats.conv_frames += n;
                d->next_off = a + len;
                d->carry_n = 0;
                d->seek = d->fpos + n >= lim;
                __asm volatile ("" ::: "memory");
                d->wr += n;
                d->fpos += n;
                return;
            }
        }
    }
    o = 8;                                            /* data word aligned in buf */
    while ((o + skip - d->carry_n) & 3) o++;
    t0 = dm_us();
    got = -1;
    if (s->sf && dmf_seek(s->sf, a) == 0)
        got = dmf_read(s->sf, buf + o, len);
    us = dm_us() - t0;
    if (us > ss_stats.max_us && us < 10000000) ss_stats.max_us = us;
    if (us < 10000000) ss_stats.rd_us += us;
    if (got < 0) { ss_stats.errors++; d->eof = 1; return; }
    ss_stats.reads++;
    ss_stats.kbytes += (uint32_t)got >> 10;
    if ((uint32_t)got <= skip) { d->eof = 1; return; }
    memcpy(buf + o - d->carry_n, d->carry, d->carry_n);
    p = buf + o + skip - d->carry_n;
    avail = d->carry_n + (uint32_t)got - skip;
    n = avail / wi.block;
    if (n > lim - d->fpos) n = lim - d->fpos;
    if (n > d->mask + 1 - (d->wr - d->rd)) n = d->mask + 1 - (d->wr - d->rd);
    if (!n) { d->eof = 1; return; }
    t0 = dm_us();
    put_frames(d, p, n, &wi, ch);
    us = dm_us() - t0;
    if (us < 10000000) ss_stats.cv_us += us;
    used = n * wi.block;
    if (avail - used < wi.block && avail - used <= sizeof d->carry && d->fpos + n < lim) {
        d->carry_n = (uint8_t)(avail - used);         /* continue right after this read */
        memcpy(d->carry, p + used, d->carry_n);
        d->next_off = a + (uint32_t)got;
        d->seek = 0;
    } else {
        d->seek = 1;                                  /* region end / ring full: jump */
    }
    __asm volatile ("" ::: "memory");                 /* frames before the count */
    d->wr += n;
    d->fpos += n;
}

int sstream_service(void)
{
    struct dm_stream *best = 0;
    uint32_t best_have = 0;
    int i, act = 0;
    if (!rings) return 0;
    for (i = 0; i < SS_COUNT; i++) {
        struct dm_stream *d = &dm_streams[i];
        uint32_t have;
        if (d->state == SS_STOP) d->state = SS_FREE;
        if (d->state == SS_REQ) {
            const struct sample *sm = d->smp;
            d->fpos = d->first;
            d->eof = 0;
            d->seek = 1;
            if (sm->head_end && d->first == sm->loaded) {   /* right after the head: no seek */
                d->next_off = sm->head_end;
                d->carry_n = sm->hcarry_n;
                memcpy(d->carry, sm->hcarry, sm->hcarry_n);
                d->seek = 0;
            }
            d->state = SS_RUN;
        }
        if (d->state != SS_RUN) continue;
        act++;
        have = d->wr - d->rd;
        if (d->eof || d->mask + 1 - have < read_frames(d->smp)) continue;
        if (!best || have < best_have) { best = d; best_have = have; }
    }
    ss_stats.active = (uint8_t)act;
    if (act > ss_stats.peak) ss_stats.peak = (uint8_t)act;
    if (!best) return 0;
    busy = 1;                                         /* before looking at hold (sstream_hold) */
    if (hold) { busy = 0; return 0; }
    fill(best);
    busy = 0;
    return 1;
}
