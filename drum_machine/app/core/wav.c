/* WAV reader (see wav.h). */
#include <string.h>
#include "wav.h"

enum { E_IO = -1, E_RIFF = -2, E_FMT = -3, E_CODEC = -4, E_BITS = -5, E_DATA = -6 };

const char *wav_error(int e)
{
    switch (e) {
    case E_IO:    return "read error";
    case E_RIFF:  return "not RIFF/WAVE";
    case E_FMT:   return "no fmt chunk";
    case E_CODEC: return "not PCM";
    case E_BITS:  return "bits not supported";
    case E_DATA:  return "no data";
    }
    return "ok";
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int wav_read_info(dmfile *f, struct wav_info *wi)
{
    uint8_t h[40];
    uint32_t off = 12, fsize = dmf_size(f);
    int have_fmt = 0, have_data = 0;
    uint16_t fmt = 0;

    memset(wi, 0, sizeof *wi);
    if (dmf_seek(f, 0) || dmf_read(f, h, 12) != 12)
        return E_IO;
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return E_RIFF;
    while (off + 8 <= fsize) {
        uint32_t len;
        if (dmf_seek(f, off) || dmf_read(f, h, 8) != 8)
            break;
        len = le32(h + 4);
        if (!memcmp(h, "fmt ", 4)) {
            uint32_t n = len < 40 ? len : 40;
            if (n < 16 || dmf_read(f, h, n) != (int)n)
                return E_FMT;
            fmt = le16(h);
            wi->channels = le16(h + 2);
            wi->rate = le32(h + 4);
            wi->block = le16(h + 12);
            wi->bits = le16(h + 14);
            if (fmt == 0xfffe && n >= 26)
                fmt = le16(h + 24);              /* sub-format GUID, first 2 bytes */
            have_fmt = 1;
        } else if (!memcmp(h, "data", 4)) {
            wi->data_off = off + 8;
            wi->data_len = len;
            if (wi->data_off + wi->data_len > fsize)     /* truncated / streaming writer */
                wi->data_len = fsize - wi->data_off;
            have_data = 1;
        } else if (!memcmp(h, "smpl", 4) && len >= 36 + 24) {
            uint8_t s[60];
            if (dmf_read(f, s, 60) == 60 && le32(s + 28) > 0) {
                wi->has_loop = 1;
                wi->loop_start = le32(s + 36 + 8);
                wi->loop_end = le32(s + 36 + 12) + 1;    /* smpl end is inclusive */
            }
        } else if (!memcmp(h, "clm ", 4) && len >= 4) {
            uint8_t s[12];
            uint32_t n = len < sizeof s ? len : sizeof s, v = 0, i;
            if (dmf_read(f, s, n) == (int)n && !memcmp(s, "<!>", 3)) {
                for (i = 3; i < n && s[i] >= '0' && s[i] <= '9'; i++) v = v * 10 + (s[i] - '0');
                if (v >= 16 && v <= 65536) wi->clm = v;
            }
        }
        off += 8 + len + (len & 1);
    }
    if (!have_fmt)
        return E_FMT;
    if (!have_data)
        return E_DATA;
    if (fmt == 3) {
        if (wi->bits != 32) return E_BITS;
        wi->is_float = 1;
    } else if (fmt != 1) {
        return E_CODEC;
    } else if (wi->bits != 8 && wi->bits != 16 && wi->bits != 24 && wi->bits != 32) {
        return E_BITS;
    }
    if (!wi->channels || !wi->rate)
        return E_FMT;
    if (wi->block < wi->channels * wi->bits / 8)
        wi->block = (uint16_t)(wi->channels * wi->bits / 8);
    wi->frames = wi->data_len / wi->block;
    if (!wi->frames)
        return E_DATA;
    if (wi->has_loop && (wi->loop_end > wi->frames || wi->loop_start >= wi->loop_end))
        wi->has_loop = 0;
    return 0;
}

/* IEEE 754 single (bits) -> int16, no FPU / soft-float library needed */
static int16_t f32_to_s16(uint32_t b)
{
    int32_t e = (int32_t)((b >> 23) & 0xff) - 127;
    uint32_t m = (b & 0x7fffff) | 0x800000;
    int32_t v;
    if (e < -16)                 /* below 1/65536: 0 */
        return 0;
    if (e >= 0)                  /* |x| >= 1.0: clip */
        return (b >> 31) ? -32768 : 32767;
    /* x * 32768 = m * 2^(e - 23 + 15) */
    v = (int32_t)(m >> (8 - e));
    if (v > 32767) v = 32767;
    return (int16_t)((b >> 31) ? -v : v);
}

static int16_t one(const uint8_t *p, const struct wav_info *wi)
{
    switch (wi->bits) {
    case 8:  return (int16_t)((p[0] - 128) * 256);
    case 16: return (int16_t)le16(p);
    case 24: return (int16_t)(p[1] | p[2] << 8);
    default: return wi->is_float ? f32_to_s16(le32(p)) : (int16_t)le16(p + 2);
    }
}

void wav_convert(const uint8_t *src, uint32_t n, const struct wav_info *wi, int16_t *dst, int out_ch)
{
    uint32_t i, bps = wi->bits / 8;
    if (wi->bits == 16 && !wi->is_float) {            /* the common case, no call per value */
        for (i = 0; i < n; i++, src += wi->block) {
            int16_t l = (int16_t)(src[0] | src[1] << 8);
            *dst++ = l;
            if (out_ch == 2) *dst++ = wi->channels > 1 ? (int16_t)(src[2] | src[3] << 8) : l;
        }
        return;
    }
    for (i = 0; i < n; i++, src += wi->block) {
        if (out_ch == 1) {
            *dst++ = one(src, wi);
        } else {
            int16_t l = one(src, wi);
            *dst++ = l;
            *dst++ = wi->channels > 1 ? one(src + bps, wi) : l;
        }
    }
}
