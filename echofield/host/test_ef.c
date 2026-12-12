/* The DP-008EX port on the PC: the integer engine (core/), the DSP module
 * (dspfx/echofx.c) through a model of the DSP runtime (rate divider 2:
 * input averaged in pairs, output interpolated), the return added to the
 * dry output.  Checks: no runaway levels, no silence, the DSP module's
 * memory within the DSP's pools.
 *   test_ef <sample.efs> <rate> <frames> <preset> <out.wav> <seconds> <scenario> [params.txt]
 * preset: index of FACTORY (params.c) or -1 = defaults; scenario play | keys | punch; then key=value overrides */
#include "common.h"
#include <math.h>
#include "ef.h"
#include "params.h"
#include "fxapi.h"
#include "adpcm.h"

#define BLK_BYTES 132u
#define SEC_BLOCKS 29u
#define SEC_PAYLOAD 3828u

char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module;

/* the DSP's pools: B 17 KB first, then A 72 KB (rt.c alloc) */
static uint32_t used_a, used_b;
static void *pool_alloc(uint32_t n)
{
    n = (n + 3) & ~3u;
    if (used_b + n <= 17408) { used_b += n; return calloc(1, n); }
    if (used_a + n <= 73728) { used_a += n; return calloc(1, n); }
    fprintf(stderr, "DSP pool full: %u bytes (A %u B %u)\n", n, used_a, used_b);
    return 0;
}
static uint32_t pool_avail(void) { return 73728 - used_a; }

static int16_t *decode_efs(const uint8_t *efs, uint32_t frames)
{
    int16_t *pcm = calloc(frames + 256, 2);
    uint32_t b, nb = (frames + 255) / 256;
    for (b = 0; b < nb; b++) {
        const uint8_t *blk = efs + (b / SEC_BLOCKS) * SEC_PAYLOAD + (b % SEC_BLOCKS) * BLK_BYTES;
        ef_ima_block(blk, pcm + b * 256);
    }
    return pcm;
}

/* the kernel's half rate back to 44.1 kHz (audio.c fill_half): the even frames the samples (7 late),
 * the odd ones a half-band FIR (31 taps, the odd phase's 8 symmetric pairs, Q14) */
static void hb_push(int16_t *out, int32_t x, int ch)
{
    static const int16_t hb_c[8] = { 10349, -3199, 1652, -934, 522, -274, 127, -50 };
    static int32_t h[2][16];
    static uint32_t w[2];
    int32_t a = 0, t;
    for (t = 0; t < 15; t++) h[ch][t] = h[ch][t + 1];
    h[ch][15] = x;
    for (t = 0; t < 8; t++) a += hb_c[t] * (h[ch][7 - t] + h[ch][8 + t]);
    a = (a + 8192) >> 14;
    out[4 * w[ch] + ch] = (int16_t)h[ch][7];
    out[4 * w[ch] + 2 + ch] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
    w[ch]++;
}

int main(int argc, char **argv)
{
    uint32_t n, rate, frames, total, done = 0, k, ph = 0;
    uint8_t *efs;
    ef_source_t src;
    ef_ctl_t *c;
    int16_t *out;
    int32_t lr[512], send[512], v[P_COUNT], prev[2] = {0, 0}, acc[2] = {0, 0}, y0[2] = {0, 0}, y1[2] = {0, 0};
    int16_t fxv[FXP_N];
    struct fx_host h;
    int preset, i;
    double secs, sumsq = 0, wet = 0, wsend = 0;
    FILE *dump;
    int32_t peak = 0;
    if (argc < 8) return 2;
    efs = file_read(argv[1], &n);
    rate = (uint32_t)atoi(argv[2]);
    frames = (uint32_t)atoi(argv[3]);
    preset = atoi(argv[4]);
    secs = atof(argv[6]);
    src.pcm = decode_efs(efs, frames);
    src.frames = frames;
    src.rate = rate;
    c = ef_ctl();
    pdefaults(v);
    if (preset >= 0) factory_values(preset, v, v);
    for (k = 9; k < (uint32_t)argc; k++) {   /* overrides: key=value */
        char *e = strchr(argv[k], '=');
        if (!e) continue;
        *e = 0;
        for (i = 0; i < P_COUNT; i++)
            if (!strcmp(PI[i].key, argv[k])) v[i] = pclamp(i, (int32_t)(atof(e + 1) * 65536.0));
    }
    for (i = 0; i < P_COUNT; i++) c->p[i] = v[i];
    if (argc > 8) {                       /* the parameters for the reference renderer */
        FILE *f = fopen(argv[8], "w");
        for (i = 0; i < P_COUNT; i++) fprintf(f, "%.6f\n", v[i] / 65536.0);
        fclose(f);
    }
    c->max_grains = 16;
    dump = getenv("EF_DUMP") ? fopen(getenv("EF_DUMP"), "wb") : 0;
    if (getenv("EF_BYPASS")) c->dbg_bypass = (uint32_t)atoi(getenv("EF_BYPASS"));   /* bit 0 tape, 1 filter, 2 send fx */
    ef_init();
    ef_set_source(&src);
    h.fs = 22050; h.div = 2; h.alloc = pool_alloc; h.avail = pool_avail; h.pool_a = 73728; h.pool_b = 17408;
    if (fx_module.init(&h)) { printf("FAIL module init\n"); return 1; }
    printf("DSP pools: A %u of 73728, B %u of 17408\n", used_a, used_b);
    for (k = 0; k < FXP_N; k++) fxv[k] = -1;
    total = (uint32_t)(secs * EF_SR);
    out = calloc(total * (44100u / EF_SR), 4);
    if (!strcmp(argv[7], "play") || !strcmp(argv[7], "punch")) c->play = 1;
    while (done < total) {
        uint32_t m = total - done < 256 ? total - done : 256, j;
        double t = done / (double)EF_SR;
        if (!strcmp(argv[7], "keys")) {
            int on = (t > 0.5 && t < 3.0) || (t > 4.0 && t < 7.0);
            if (on && !c->nnotes) {
                c->note[0] = 0; c->vel[0] = 100;
                c->nnotes = 1;
                if (t > 4.0) { c->note[1] = 7; c->vel[1] = 100; c->note[2] = 12; c->vel[2] = 100; c->nnotes = 3; }
                c->note_seq++;
            } else if (!on && c->nnotes) c->nnotes = 0;
        }
        if (!strcmp(argv[7], "punch"))    /* every performance effect in turn, 0.6 s each from 1 s */
            c->punch = t < 1.0 ? 0 : (int)((t - 1.0) / 0.6) < PUNCH_COUNT ? 1u << (int)((t - 1.0) / 0.6) : 0;
        if (argv[7][0] == 'p' && argv[7][1] >= '0' && argv[7][1] <= '9') {   /* p<k>: punch k held from 1 s */
            c->play = 1;
            c->punch = done >= EF_SR ? 1u << atoi(argv[7] + 1) : 0;
        }
        ef_render(lr, send, m);
        /* the parameters the app would send to the DSP (here every block) */
        for (k = 0; k < FXP_N; k++)
            if (ef_meter()->fx[k] != fxv[k]) {
                fxv[k] = ef_meter()->fx[k];
                fx_module.set_param(k, k == FXP_TIME ? (fxv[k] - 17 < 1 ? 1 : fxv[k] - 17) : fxv[k]);
                if (getenv("EF_PAR")) fprintf(stderr, "t=%.2f p%u=%d\n", t, k, fxv[k]);
            }
        if (EF_SR == 22050) {             /* the kernel's half rate: the send written twice a frame, the */
            for (j = 0; j < m; j++) {     /* DSP at div 2 averages the pair (the same value); its return averaged two by two */
                int32_t io[2];
                for (k = 0; k < 2; k++) io[k] = clip16((send[2 * j + k] + 0x80) >> 8);
                wsend += (double)io[0] * io[0] * 4 / 1073741824.0;
                fx_module.process(io, io, 1);
                wet += (double)io[0] * io[0] / 1073741824.0;
                for (k = 0; k < 2; k++) lr[2 * j + k] += io[k] * 256;
            }
        } else
        /* the runtime at div 2: the send as 16-bit, pairs averaged, the output interpolated back */
        for (j = 0; j < m; j++) {
            int32_t s16[2], o[2];
            for (k = 0; k < 2; k++) {
                s16[k] = clip16((send[2 * j + k] + 0x80) >> 8);
                acc[k] += s16[k];
            }
            if (++ph >= 2) {
                int32_t io[2] = {acc[0] >> 1, acc[1] >> 1};
                ph = 0;
                acc[0] = acc[1] = 0;
                wsend += (double)io[0] * io[0] * 4 / 1073741824.0;
                if (dump) { float d2[2] = {io[0] * 2 / 32768.0f, io[1] * 2 / 32768.0f}; fwrite(d2, 4, 2, dump); }
                fx_module.process(io, io, 1);
                wet += (double)io[0] * io[0] / 1073741824.0;
                y0[0] = y1[0]; y0[1] = y1[1];
                y1[0] = io[0]; y1[1] = io[1];
            }
            for (k = 0; k < 2; k++) {
                o[k] = ph ? (y0[k] + y1[k]) >> 1 : y0[k];   /* as rt.c: between the last two, one frame late */
                lr[2 * j + k] += o[k] * 256;   /* the kernel's return at level 127 (x 258 >> 7 ~ unity) */
            }
            (void)prev;
        }
        if (getenv("EF_WET") && (done + m) % (EF_SR / 10) < m) {
            fprintf(stderr, "%.1f/%.1f ", 10 * log10(wet / 2205 + 1e-15), 10 * log10(wsend / 2205 + 1e-15));
            wet = wsend = 0;
        }
        ef_post(lr, m, 32768);
        if (getenv("EF_AGC") && done % (EF_SR / 4) < m) fprintf(stderr, "%.2f/%d ", ef_meter()->agc / 4096.0, ef_meter()->grains);   /* gain / grains, every 0.25 s */
        for (j = 0; j < 2 * m; j++) {
            int32_t y = (lr[j] + 0x80) >> 8;
            if (EF_SR == 22050) hb_push(out, clip16(y), j & 1);
            else out[2 * done + j] = clip16(y);
            sumsq += (double)y * y;
            if (abs(y) > peak) peak = abs(y);
        }
        done += m;
    }
    wav_write(argv[5], out, total * (44100u / EF_SR));
    printf("%s: rms %.1f dBFS peak %.1f dBFS grains %d\n", argv[5], 10 * __builtin_log10(sumsq / (2.0 * total) / 1073741824.0 + 1e-12),
           20 * __builtin_log10(peak / 32768.0 + 1e-9), ef_meter()->grains);
    return 0;
}
