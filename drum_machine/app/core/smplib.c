/* Sample library (see smplib.h). */
#include <string.h>
#include <stdio.h>
#include "smplib.h"
#include "engine.h"

static struct sample *tab[SMP_MAX];
static struct sample pool[SMP_MAX];

void smp_init(void)
{
    memset(tab, 0, sizeof tab);
    memset(pool, 0, sizeof pool);
}

static int same_path(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {          /* FAT is case-insensitive */
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

/* stream = 1: only the head in memory, the file kept open for the stream
 * service (a sample no longer than the head is loaded whole anyway) */
static int load(struct sample *s, int stream, const char **err)
{
    const char *path = s->path;
    struct wav_info wi;
    dmfile *f;
    int r, ch, head;
    uint32_t want, done = 0, bytes;
    uint8_t *buf;
    static uint8_t chunk[8192];

    f = dmf_open(path, DMF_READ);
    if (!f) { *err = "not found"; return -1; }
    r = wav_read_info(f, &wi);
    if (r) { *err = wav_error(r); dmf_close(f); return -1; }
    ch = wi.channels > 1 ? 2 : 1;
    want = wi.frames;
    head = stream && wi.frames > smp_head_frames(wi.data_off, wi.block);
    if (head) {
        want = smp_head_frames(wi.data_off, wi.block);
        if (sstream_rings()) { *err = "no memory to stream"; dmf_close(f); return -1; }
    }
    bytes = want * ch * 2;
    s->data = (int16_t *)dm_alloc(bytes);
    if (!s->data) { *err = "memory full"; dmf_close(f); return -1; }
    s->frames = wi.frames;
    s->rate = wi.rate;
    s->channels = (uint8_t)ch;
    s->src_bits = (uint8_t)wi.bits;
    s->src_float = (uint8_t)wi.is_float;
    s->src_channels = wi.channels;
    s->src_block = wi.block;
    s->has_loop = (uint8_t)wi.has_loop;
    s->loop_start = wi.loop_start;
    s->loop_end = wi.loop_end;
    s->wt_frame = wi.clm;
    s->data_off = wi.data_off;
    s->sf = 0;
    dm_basename_noext(s->name, s->path, sizeof s->name);
    dmf_seek(f, wi.data_off);
    buf = chunk;
    while (done < want) {
        uint32_t n = sizeof chunk / wi.block;
        int got;
        if (n > want - done) n = want - done;
        got = dmf_read(f, buf, n * wi.block);
        if (got <= 0) break;
        n = (uint32_t)got / wi.block;
        wav_convert(buf, n, &wi, s->data + done * ch, ch);
        done += n;
        if ((done & 0xffff) < n || done == want)
            dm_progress(s->name, done, want);
    }
    s->loaded = done;
    if (done < want && done < s->frames)   /* short read: keep what came */
        s->frames = done;
    if (!done) { dmf_close(f); dm_free(s->data); s->data = 0; *err = "empty file"; return -1; }
    if (head && s->loaded < s->frames) {
        /* the head ends on a read boundary: keep the bytes of the frame cut there */
        uint32_t at = wi.data_off + s->loaded * wi.block;
        s->head_end = (at + SS_RB - 1) & ~(uint32_t)(SS_RB - 1);
        s->hcarry_n = (uint8_t)(s->head_end - at);
        if (s->head_end - at >= sizeof s->hcarry ||
            (s->hcarry_n && (dmf_seek(f, at) || dmf_read(f, s->hcarry, s->hcarry_n) != s->hcarry_n)))
            s->head_end = 0;                  /* not usable: the stream seeks */
        if (dmf_fastseek(f))               /* seeks without reading the FAT */
            ss_stats.fs_fail++;
        s->sf = (struct dmfile *)f;
    } else {
        dmf_close(f);
    }
    return 0;
}

/* no streamed sample left: give the rings back */
static void rings_check(void)
{
    if (!smp_streamed()) sstream_rings_free();
}

/* the engine and the stream service let go of s's memory and file */
static void unhook(struct sample *s)
{
    engine_kill_sample(s);
    if (s->sf) {
        sstream_forget(s);
        dmf_close((dmfile *)s->sf);
        s->sf = 0;
    }
}

/* load s again, whole (stream 0) or head + stream (1); on failure s stays as it was */
static int reload(struct sample *s, int stream, const char **err)
{
    static struct sample t;
    memset(&t, 0, sizeof t);
    dm_strlcpy(t.path, s->path, sizeof t.path);
    if (load(&t, stream, err)) {
        rings_check();
        return -1;
    }
    /* kit slots still point at s: loaded = 0 makes the engine skip it
     * (start_voice) until the new data is in place */
    s->loaded = 0;
    __asm volatile ("" ::: "memory");
    unhook(s);                            /* its voices are gone after this */
    dm_free(s->data);
    t.refs = s->refs;
    t.ram_refs = s->ram_refs;
    {
        uint32_t ld = t.loaded;
        t.loaded = 0;
        *s = t;
        __asm volatile ("" ::: "memory");
        s->loaded = ld;
    }
    rings_check();
    return 0;
}

struct sample *smp_get(const char *rel, int stream, const char **err)   /* rel: absolute path */
{
    int i, fr = -1;
    const char *dummy;
    if (!err) err = &dummy;
    *err = "";
    for (i = 0; i < SMP_MAX; i++) {
        if (tab[i] && same_path(tab[i]->path, rel)) {
            struct sample *s = tab[i];
            if (!stream && s->sf && reload(s, 0, err))   /* someone wants it whole now */
                return 0;
            s->refs++;
            s->ram_refs += !stream;
            return s;
        }
        if (!tab[i] && fr < 0) fr = i;
    }
    if (fr < 0) { *err = "too many samples"; return 0; }
    struct sample *s = &pool[fr];
    memset(s, 0, sizeof *s);
    dm_strlcpy(s->path, rel, sizeof s->path);
    if (load(s, stream, err)) {
        rings_check();
        return 0;
    }
    s->refs = 1;
    s->ram_refs = !stream;
    tab[fr] = s;
    return s;
}

void smp_put(struct sample *s, int stream)
{
    int i;
    const char *e;
    if (!s) return;
    if (!stream && s->ram_refs > 0) s->ram_refs--;
    if (--s->refs > 0) {
        /* nobody wants it whole any more: back to head + stream */
        if (!s->ram_refs && !s->sf && s->frames > smp_head_frames(s->data_off, s->src_block))
            reload(s, 1, &e);
        return;
    }
    for (i = 0; i < SMP_MAX; i++)
        if (tab[i] == s) tab[i] = 0;
    unhook(s);
    dm_free(s->data);
    s->data = 0;
    rings_check();
}

struct sample *smp_reload(const char *path, uint32_t *old_rate)
{
    int i;
    const char *e;
    for (i = 0; i < SMP_MAX; i++)
        if (tab[i] && same_path(tab[i]->path, path)) {
            *old_rate = tab[i]->rate;
            if (reload(tab[i], tab[i]->ram_refs == 0, &e)) return 0;
            return tab[i];
        }
    return 0;
}

int smp_streamed(void)
{
    int i, n = 0;
    for (i = 0; i < SMP_MAX; i++) n += tab[i] && tab[i]->sf;
    return n;
}

uint32_t smp_head_frames(uint32_t data_off, uint32_t block)
{
    uint32_t e;
    if (!block) return SS_HEAD_MIN;
    e = (data_off + SS_HEAD_MIN * block + SS_RB - 1) & ~(uint32_t)(SS_RB - 1);
    return (e - data_off) / block;
}

uint32_t smp_ram_bytes(const char *path)
{
    struct wav_info wi;
    dmfile *f = dmf_open(path, DMF_READ);
    int r;
    if (!f) return 0;
    r = wav_read_info(f, &wi);
    dmf_close(f);
    if (r) return 0;
    return wi.frames * (wi.channels > 1 ? 4u : 2u);
}

int smp_count(void)
{
    int i, n = 0;
    for (i = 0; i < SMP_MAX; i++) n += tab[i] != 0;
    return n;
}

struct sample *smp_at(int k)
{
    int i;
    for (i = 0; i < SMP_MAX; i++)
        if (tab[i] && k-- == 0) return tab[i];
    return 0;
}

void smp_rename(const char *from, const char *to)
{
    int i;
    for (i = 0; i < SMP_MAX; i++)
        if (tab[i] && same_path(tab[i]->path, from))
            dm_strlcpy(tab[i]->path, to, sizeof tab[i]->path);
}
