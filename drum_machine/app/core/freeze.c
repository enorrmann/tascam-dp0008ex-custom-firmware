/* Sample freeze (see freeze.h). */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "freeze.h"
#include "engine.h"
#include "dmio.h"
#include "tables.h"
#include "wavetable.h"

int fz_possible(const struct kit_slot *ks)
{
    return ks->smp && ks->file[0] && ks->p.chop < 2;
}

uint32_t fz_bytes(const struct sample *z)
{
    return z ? z->loaded * z->channels * 2u : 0;
}

static uint32_t fnv(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

uint32_t fz_key(const struct kit_slot *ks, int env_on)
{
    struct sound_params p = ks->p;
    const struct sample *s = ks->smp;
    uint32_t h = 2166136261u, v[11];
    /* applied live on the copy: not part of the key */
    p.vol = p.pan = 0;
    p.vel_sens = p.choke = p.release = p.f_release = 0;
    p.detune = p.auto_pan = p.lvl_jit = 0;
    p.freeze = 0;
    p.send = p.send2 = 0;               /* effect sends: the external FX, applied live */
    if (p.mode == PM_ONESHOT) p.fz_len = 0;
    if (!p.pe_depth) p.pe_mode = p.pe_attack = p.pe_decay = p.pe_sustain = p.pe_release = p.pe_vel = 0;
    /* only what stays the same from one session to the next (no
     * pointers): the key is also stored in the saved copy (fz_save) */
    h = fnv(h, &p, offsetof(struct sound_params, rev_knob));   /* rev_knob: not sound */
    if (p.unison >= 2) {                 /* baked; off: the key as before unison existed */
        uint8_t u[2] = { p.unison, p.uni_detune };
        h = fnv(h, u, 2);
    }
    h = fnv(h, ks->file, (uint32_t)strlen(ks->file));
    v[0] = s ? s->frames : 0;
    v[1] = s ? s->rate : 0;
    v[2] = s ? s->src_channels : 0;
    v[3] = s ? (uint32_t)s->src_bits << 8 | s->src_float : 0;   /* converted on import */
    v[4] = ks->start; v[5] = ks->end; v[6] = ks->loop_start; v[7] = ks->loop_end;
    v[8] = ks->wt ? ks->wt->nf : 0;      /* wave: precalculated table or not */
    v[9] = ks->wt ? ks->wt->levels : 0;
    v[10] = (uint32_t)env_on;
    { int k; for (k = 0; k < 11; k++) {  /* bytes in a fixed order: same key on the PC */
        uint8_t b[4] = { (uint8_t)v[k], (uint8_t)(v[k] >> 8), (uint8_t)(v[k] >> 16), (uint8_t)(v[k] >> 24) };
        h = fnv(h, b, 4);
    } }
    return h ? h : 1;
}

void fz_free(struct sample *z)
{
    if (!z) return;
    engine_kill_sample(z);
    dm_free(z->data);
    dm_free(z);
}

static uint32_t mulq16(uint32_t a, uint32_t b)
{
    uint32_t ah = a >> 16, al = a & 0xffff, bh = b >> 16, bl = b & 0xffff;
    return ah * bh * 65536 + ah * bl + al * bh + ((al * bl) >> 16);
}

static uint32_t pow2c(int32_t c)                 /* 2^(c/1200), Q16 */
{
    int32_t oct = 0;
    uint32_t v;
    while (c < 0) { c += 1200; oct--; }
    while (c >= 1200) { c -= 1200; oct++; }
    v = mulq16(tab_semi[c / 100], tab_cents[c % 100]);
    return oct >= 0 ? v << oct : v >> -oct;
}

/* one-shot: frames the note lasts at most (the slowest pitch the pitch
 * envelope can reach), capped */
static uint32_t oneshot_frames(const struct kit_slot *ks, uint32_t rate, uint32_t cap)
{
    const struct sample *s = ks->smp;
    const struct sound_params *p = &ks->p;
    uint32_t total = s->frames, st, en, len, step, q;
    int32_t c = p->tune * 100 + p->fine, d = p->pe_depth < 0 ? -p->pe_depth : p->pe_depth;
    st = ks->start < total ? ks->start : 0;
    en = ks->end && ks->end <= total ? ks->end : total;
    if (en <= st) { st = 0; en = total; }
    len = en - st;
    c -= d * 100;
    if (p->unison >= 2) c -= p->uni_detune;      /* the lowest unison voice */
    /* step = (s->rate / rate) * 2^(c/1200), Q16 */
    step = mulq16((s->rate / 100 << 16) / (rate / 100), pow2c(c));
    q = step >> 8;
    if (!q) q = 1;
    if (len / q > (cap >> 8)) return cap;
    len = (len / q) << 8;
    return len + 1024 > cap ? cap : len + 1024;
}

struct sample *fz_build(const struct kit_slot *ks, uint32_t rate, const char **err)
{
    const struct sample *s = ks->smp;
    const struct sound_params *p = &ks->p;
    struct sample *z;
    uint32_t cap, hold = 0, n, bytes;
    int ch;
    int16_t *buf;
    *err = "";
    if (!fz_possible(ks)) { *err = p->chop >= 2 ? "not with chop" : "no sample"; return 0; }
    if (!s->data || s->sf) { *err = "sample not in RAM"; return 0; }
    /* stereo when the sample is, when grains are panned one by one, or
     * with unison (its voices are spread across the stereo field) */
    ch = s->channels == 2 || (p->mode == PM_GRAIN && p->auto_pan) || p->unison >= 2 ? 2 : 1;
    if (p->mode == PM_ONESHOT) cap = oneshot_frames(ks, rate, FZ_MAX_SECS * rate);
    else cap = hold = (uint32_t)(p->fz_len ? p->fz_len : FZ_LEN_DEF) * rate / 2;
    bytes = cap * (uint32_t)ch * 2;
    buf = (int16_t *)dm_alloc(bytes);
    if (!buf) { *err = "memory full"; return 0; }
    z = (struct sample *)dm_alloc(sizeof *z);
    if (!z) { dm_free(buf); *err = "memory full"; return 0; }
    n = engine_freeze_render(ks, buf, ch, cap, hold);
    if (!n) { dm_free(buf); dm_free(z); *err = "nothing rendered"; return 0; }
    if (n < cap - cap / 4) {                     /* much shorter than reserved: exact size */
        int16_t *b2 = (int16_t *)dm_alloc(n * (uint32_t)ch * 2);
        if (b2) {
            memcpy(b2, buf, n * (uint32_t)ch * 2);
            dm_free(buf);
            buf = b2;
        }
    }
    memset(z, 0, sizeof *z);
    dm_strlcpy(z->name, s->name, sizeof z->name);
    z->data = buf;
    z->frames = z->loaded = n;
    z->rate = rate;
    z->channels = (uint8_t)ch;
    z->src_channels = (uint16_t)ch;
    z->src_bits = 16;
    z->src_block = (uint16_t)(ch * 2);
    z->refs = 1;
    return z;
}

/* ---------------------------------------------------------------- */
/* The copy on the card: a plain 16-bit PCM WAV (any player opens it)
 * with a "dmfz" chunk before the data: magic, version, key.  Layout fixed:
 *   RIFF size WAVE | fmt 16 | dmfz 12: "FRZ1" key rate | data n  (64 bytes) */
#define FZ_HDR 64
static uint8_t fzbuf[4096];

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int fz_save(const struct sample *z, const char *path, uint32_t key)
{
    char tmp[DM_PATH_MAX + 8];
    uint32_t data = z->loaded * z->channels * 2, done = 0, total = z->loaded * z->channels;
    uint8_t *h = fzbuf;
    dmfile *f;
    int ok = 1, hl = key ? FZ_HDR : 44;       /* key 0: plain WAV, no dmfz chunk */
    snprintf(tmp, sizeof tmp, "%s.part", path);
    f = dmf_open(tmp, DMF_WRITE);
    if (!f) return -1;
    dmf_expand(f, (uint32_t)hl + data);
    memcpy(h, "RIFF", 4); put32(h + 4, (uint32_t)hl - 8 + data); memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4); put32(h + 16, 16);
    put16(h + 20, 1); put16(h + 22, z->channels); put32(h + 24, z->rate);
    put32(h + 28, z->rate * z->channels * 2); put16(h + 32, z->channels * 2u); put16(h + 34, 16);
    memcpy(h + 36, "dmfz", 4); put32(h + 40, 12); memcpy(h + 44, "FRZ1", 4);
    put32(h + 48, key); put32(h + 52, z->rate);
    memcpy(h + 56, "data", 4); put32(h + 60, data);
    if (!key) memmove(h + 36, h + 56, 8);   /* data right after fmt */
    if (dmf_write(f, h, (uint32_t)hl) != hl) ok = 0;
    while (ok && done < total) {              /* int16 in CPU order -> little-endian */
        uint32_t n = total - done > sizeof fzbuf / 2 ? sizeof fzbuf / 2 : total - done, i;
        for (i = 0; i < n; i++) put16(fzbuf + 2 * i, (uint16_t)z->data[done + i]);
        if (dmf_write(f, fzbuf, 2 * n) != (int)(2 * n)) ok = 0;
        done += n;
    }
    dmf_close(f);
    if (ok) {
        dm_remove(path);
        if (dm_rename(tmp, path)) ok = 0;
    }
    if (!ok) dm_remove(tmp);
    return ok ? 0 : -1;
}

struct sample *fz_load(const char *path, uint32_t key, const char *name)
{
    dmfile *f = dmf_open(path, DMF_READ);
    uint8_t *h = fzbuf;
    struct sample *z = 0;
    int16_t *d = 0;
    uint32_t ch, rate, data, frames, done = 0, total;
    if (!f) return 0;
    if (dmf_read(f, h, 64) != 64 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4) ||
        memcmp(h + 12, "fmt ", 4) || get32(h + 16) != 16 || (get32(h + 20) & 0xffff) != 1 ||
        (get32(h + 32) >> 16) != 16 || memcmp(h + 36, "dmfz", 4) || memcmp(h + 44, "FRZ1", 4) ||
        get32(h + 48) != key || memcmp(h + 56, "data", 4))
        goto out;                                 /* not ours, or other settings */
    ch = get32(h + 20) >> 16;
    rate = get32(h + 24);
    data = get32(h + 60);
    if ((ch != 1 && ch != 2) || rate != get32(h + 52) || !data || dmf_size(f) < 64 + data) goto out;
    frames = data / (ch * 2);
    total = frames * ch;
    d = (int16_t *)dm_alloc(total * 2);
    z = (struct sample *)dm_alloc(sizeof *z);
    if (!d || !z) goto out;
    while (done < total) {
        uint32_t n = total - done > sizeof fzbuf / 2 ? sizeof fzbuf / 2 : total - done, i;
        if (dmf_read(f, fzbuf, 2 * n) != (int)(2 * n)) goto out;
        for (i = 0; i < n; i++) d[done + i] = (int16_t)(fzbuf[2 * i] | fzbuf[2 * i + 1] << 8);
        done += n;
    }
    dmf_close(f);
    memset(z, 0, sizeof *z);
    dm_strlcpy(z->name, name, sizeof z->name);
    z->data = d;
    z->frames = z->loaded = frames;
    z->rate = rate;
    z->channels = (uint8_t)ch;
    z->src_channels = (uint16_t)ch;
    z->src_bits = 16;
    z->src_block = (uint16_t)(ch * 2);
    z->refs = 1;
    return z;
out:
    dmf_close(f);
    if (d) dm_free(d);
    if (z) dm_free(z);
    return 0;
}

void fz_resample_params(const struct kit_slot *ks, struct sound_params *o)
{
    const struct sound_params *p = &ks->p;
    sound_defaults(o);                         /* flat envelope, no filter, tune 0 */
    o->vol = p->vol; o->pan = p->pan; o->vel_sens = p->vel_sens;
    o->release = p->release; o->choke = p->choke;
    o->detune = p->detune; o->auto_pan = p->auto_pan; o->lvl_jit = p->lvl_jit;
    o->mode = p->mode == PM_ONESHOT ? PM_ONESHOT : PM_GATE;   /* held modes were rendered held */
}
