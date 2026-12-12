/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the sources (sounds.h). */
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "ff.h"
#include "sounds.h"
#include "adpcm.h"

#define SEC_BLOCKS 29u                    /* EFB1: 29 blocks of 132 bytes a 3828-byte payload */
#define SEC_PAYLOAD 3828u
#define BLK_BYTES 132u
#define PAD 256u                          /* past the end: the grains' last block reads up to 256 + 1 */

static int16_t *alloc_pcm(uint32_t frames)
{
    return (int16_t *)pool_alloc((frames + PAD) * 2u);
}

int snd_factory(int i, ef_source_t *s)
{
    const struct fsound *f;
    uint32_t b, nb;
    int16_t *pcm;
    if (i < 0 || i >= NFSOUND) return -1;
    f = &FSOUND[i];
    nb = (f->frames + 255u) / 256u;
    if ((uint32_t)(f->e - f->b) < ((nb + SEC_BLOCKS - 1u) / SEC_BLOCKS - 1u) * SEC_PAYLOAD + ((nb - 1u) % SEC_BLOCKS + 1u) * BLK_BYTES)
        return -2;
    pcm = alloc_pcm(nb * 256u);
    if (!pcm) return -3;
    for (b = 0; b < nb; b++)
        ef_ima_block(f->b + (b / SEC_BLOCKS) * SEC_PAYLOAD + (b % SEC_BLOCKS) * BLK_BYTES, pcm + b * 256u);
    memset(pcm + nb * 256u, 0, PAD * 2u);
    s->pcm = pcm;
    s->frames = f->frames;
    s->rate = f->rate;
    return 0;
}

int snd_factory_find(const char *name)
{
    int i;
    for (i = 0; i < NFSOUND; i++)
        if (!strcmp(FSOUND[i].name, name)) return i;
    return -1;
}

/* ---------------------------------------------------------------- WAV in */
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* IEEE float32 (its bits) -> 16-bit, clipped: no FPU */
static int32_t f32_to_16(uint32_t u)
{
    int32_t e = (int32_t)((u >> 23) & 255u) - 135, v;   /* value x 2^15 = mant x 2^(e) */
    uint32_t m = (u & 0x7fffffu) | 0x800000u;
    if (((u >> 23) & 255u) == 0) return 0;
    if (e >= 0) v = e > 8 ? 32767 : (int32_t)(m << e);
    else v = e <= -24 ? 0 : (int32_t)(m >> -e);
    if (v > 32767) v = 32767;
    return (u >> 31) ? -v : v;
}

/* the fmt and data chunks; 0 = ok, else an error text */
struct wavh { uint32_t fmt, ch, rate, bits, align, data, data_len; };
static const char *wav_head(FIL *f, struct wavh *w)
{
    UINT got;
    uint8_t h[24];
    uint32_t pos = 12;
    int have_fmt = 0;
    memset(w, 0, sizeof *w);
    if (f_read(f, h, 12, &got) != FR_OK || got != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return "not a WAV";
    for (;;) {                            /* the chunks: fmt, then data */
        uint32_t len;
        if (f_lseek(f, pos) != FR_OK || f_read(f, h, 8, &got) != FR_OK || got != 8) break;
        len = le32(h + 4);
        if (!memcmp(h, "fmt ", 4)) {
            uint8_t b[40];
            UINT n = len < sizeof b ? len : sizeof b;
            if (f_read(f, b, n, &got) != FR_OK || got < 16) break;
            w->fmt = le16(b);
            w->ch = le16(b + 2);
            w->rate = le32(b + 4);
            w->align = le16(b + 12);
            w->bits = le16(b + 14);
            if (w->fmt == 0xfffeu && got >= 26) w->fmt = le16(b + 24);   /* extensible: the subformat's tag */
            have_fmt = 1;
        } else if (!memcmp(h, "data", 4)) {
            w->data = pos + 8;
            w->data_len = len;
            break;
        }
        pos += 8 + len + (len & 1u);
    }
    if (!have_fmt || !w->data) return "no fmt / data";
    if (!((w->fmt == 1 && (w->bits == 8 || w->bits == 16 || w->bits == 24 || w->bits == 32)) || (w->fmt == 3 && w->bits == 32)))
        return "format not read";
    if (!w->ch || w->ch > 8 || w->align != w->ch * w->bits / 8 || w->rate < 4000 || w->rate > 192000) return "bad fmt";
    if (w->rate > 96000) return "rate too high";
    return 0;
}

const char *snd_wav_info(const char *path, struct snd_info *i)
{
    FIL f;
    struct wavh w;
    const char *err;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    err = wav_head(&f, &w);
    f_close(&f);
    if (err) return err;
    i->rate = w.rate;
    i->bits = w.bits;
    i->ch = w.ch;
    i->frames = w.data_len / w.align;
    i->flt = w.fmt == 3;
    return 0;
}

static uint8_t buf[4096];                 /* the file I/O's (one at a time, the UI task) */

const char *snd_wav_load(const char *path, ef_source_t *s, void (*progress)(uint32_t, uint32_t))
{
    FIL f;
    UINT got;
    struct wavh w;
    const char *err;
    uint32_t fmt, ch, rate, bits, align, frames, out_n, k, done = 0;
    uint32_t half, acc = 0;
    int16_t *pcm;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    if ((err = wav_head(&f, &w))) { f_close(&f); return err; }
    fmt = w.fmt;
    ch = w.ch;
    rate = w.rate;
    bits = w.bits;
    align = w.align;
    frames = w.data_len / align;
    half = rate > 48000;                  /* 88.2 / 96 kHz: halved */
    out_n = half ? frames / 2 : frames;
    if (out_n > EF_MAX_FRAMES) out_n = EF_MAX_FRAMES;
    if (out_n < 512) { f_close(&f); return "too short"; }
    frames = half ? out_n * 2 : out_n;
    pcm = alloc_pcm(out_n);
    if (!pcm) { f_close(&f); return "no memory"; }
    f_lseek(&f, w.data);
    k = 0;
    while (done < frames) {
        uint32_t want = (frames - done) * align, i, n;
        const uint8_t *p = buf;
        if (want > sizeof buf - sizeof buf % align) want = sizeof buf - sizeof buf % align;
        if (f_read(&f, buf, want, &got) != FR_OK || got < align) break;
        n = got / align;
        for (i = 0; i < n; i++, p += align) {
            int32_t sum = 0, v;
            uint32_t c;
            for (c = 0; c < ch; c++) {
                const uint8_t *q = p + c * (bits / 8);
                switch (bits) {
                case 8: v = ((int32_t)q[0] - 128) << 8; break;
                case 16: v = (int16_t)le16(q); break;
                case 24: v = (int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 16; break;
                default: v = fmt == 3 ? f32_to_16(le32(q)) : (int32_t)le32(q) >> 16; break;
                }
                sum += v;
            }
            v = ch == 1 ? sum : ch == 2 ? sum >> 1 : sum / (int32_t)ch;
            if (half) {
                if (!((done + i) & 1u)) { acc = (uint32_t)v; continue; }
                v = ((int32_t)acc + v) >> 1;
            }
            if (k < out_n) pcm[k++] = (int16_t)v;
        }
        done += n;
        if (progress && (done & 0xffffu) < n) progress(done, frames);
    }
    f_close(&f);
    if (k < 512) { pool_free(pcm); return "read error"; }
    memset(pcm + k, 0, PAD * 2u);
    s->pcm = pcm;
    s->frames = k;
    s->rate = half ? rate / 2 : rate;
    return 0;
}

/* ---------------------------------------------------------------- WAV out */
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffffu); put16(p + 2, v >> 16); }

int snd_wav_save(const char *path, const int16_t *pcm, uint32_t frames, uint32_t rate)
{
    uint8_t h[44];
    FIL f;
    UINT put;
    uint32_t done = 0;
    int bad = 0;
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + frames * 2);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);
    put16(h + 22, 1);
    put32(h + 24, rate);
    put32(h + 28, rate * 2);
    put16(h + 32, 2);
    put16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32(h + 40, frames * 2);
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return -1;
    if (f_write(&f, h, 44, &put) != FR_OK || put != 44) bad = 1;
    while (!bad && done < frames) {       /* little-endian 16-bit (this CPU: big-endian) */
        uint32_t n = frames - done, i;
        if (n > sizeof buf / 2) n = sizeof buf / 2;
        for (i = 0; i < n; i++) put16(buf + 2 * i, (uint16_t)pcm[done + i]);
        if (f_write(&f, buf, n * 2, &put) != FR_OK || put != n * 2) bad = 1;
        done += n;
    }
    if (f_close(&f) != FR_OK) bad = 1;
    if (bad) f_unlink(path);
    return bad ? -2 : 0;
}

/* ---------------------------------------------------------------- files */
int snd_stat(const char *path, uint32_t *size, char *sfn, size_t n)
{
    FILINFO fi;
    if (f_stat(path, &fi) != FR_OK) return 0;
    if (size) *size = (uint32_t)fi.fsize;
    if (sfn && n) {
        strncpy(sfn, fi.altname[0] ? fi.altname : fi.fname, n - 1);
        sfn[n - 1] = 0;
    }
    return fi.fattrib & AM_DIR ? 2 : 1;
}

int snd_copy(const char *src, const char *dst, void (*progress)(uint32_t, uint32_t))
{
    FIL a, b;
    UINT got, put;
    uint32_t total, done = 0;
    int bad = 0;
    if (f_open(&a, src, FA_READ) != FR_OK) return -1;
    if (f_open(&b, dst, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { f_close(&a); return -2; }
    total = (uint32_t)f_size(&a);
    while (done < total) {
        if (f_read(&a, buf, sizeof buf, &got) != FR_OK || !got) { bad = 1; break; }
        if (f_write(&b, buf, got, &put) != FR_OK || put != got) { bad = 1; break; }
        done += got;
        if (progress && (done & 0x3ffffu) < got) progress(done, total);
    }
    f_close(&a);
    if (f_close(&b) != FR_OK) bad = 1;
    if (bad) f_unlink(dst);
    return bad ? -3 : 0;
}
