/* The FM-1 engine (float, ../../../echofield-fm1/app/dsp/engine.c) on the PC: the reference.
 *   ref_render <sample.efs> <rate> <frames> <params.txt> <out.wav> <seconds> <scenario>
 * params.txt: P_COUNT floats (test_ef writes it).  scenario: play | keys */
#include "common.h"
#include <math.h>
#include "out/ref_engine.c"   /* the FM-1 engine.c, instrumented by the Makefile (its statics: the automatic gain, the wet) */

int main(int argc, char **argv)
{
    uint32_t n, rate, frames, k, total, done = 0;
    uint8_t *efs;
    ef_source_t src;
    ef_ctl_t *c;
    FILE *pf;
    int16_t *out;
    int32_t lr[512];
    float secs;
    if (argc < 8) return 2;
    efs = file_read(argv[1], &n);
    rate = (uint32_t)atoi(argv[2]);
    frames = (uint32_t)atoi(argv[3]);
    secs = (float)atof(argv[6]);
    memset(&src, 0, sizeof src);
    src.nsec = (n + EF_SEC_PAYLOAD - 1) / EF_SEC_PAYLOAD;
    for (k = 0; k < src.nsec; k++) src.sec[k] = efs + k * EF_SEC_PAYLOAD;
    src.frames = frames;
    src.rate = rate;
    c = ef_ctl();
    pf = fopen(argv[4], "r");
    for (k = 0; k < P_COUNT; k++) if (fscanf(pf, "%f", (float *)&c->p[k]) != 1) return 3;
    fclose(pf);
    c->max_grains = 16;
    if (getenv("EF_DUMP")) ref_dump = fopen(getenv("EF_DUMP"), "wb");
    if (getenv("EF_BYPASS")) c->dbg_bypass = (uint32_t)atoi(getenv("EF_BYPASS"));   /* bit 0 tape, 1 filter, 2 send fx */
    ef_init();
    ef_set_source(&src);
    total = (uint32_t)(secs * 44100.0f);
    out = calloc(total, 4);
    if (!strcmp(argv[7], "play") || !strcmp(argv[7], "punch")) c->play = 1;
    while (done < total) {
        uint32_t m = total - done < 256 ? total - done : 256, i;
        if (!strcmp(argv[7], "keys")) {
            float t = (float)done / 44100.0f;
            int on = (t > 0.5f && t < 3.0f) || (t > 4.0f && t < 7.0f);
            if (on && !c->nnotes) {
                c->note[0] = 0; c->vel[0] = 100;
                c->nnotes = 1;
                if (t > 4.0f) { c->note[1] = 7; c->vel[1] = 100; c->note[2] = 12; c->vel[2] = 100; c->nnotes = 3; }
                c->note_seq++;
            } else if (!on && c->nnotes) c->nnotes = 0;
        }
        if (!strcmp(argv[7], "punch")) {   /* as test_ef: every performance effect in turn */
            float t = (float)done / 44100.0f;
            c->punch = t < 1.0f ? 0 : (int)((t - 1.0f) / 0.6f) < PUNCH_COUNT ? 1u << (int)((t - 1.0f) / 0.6f) : 0;
        }
        if (argv[7][0] == 'p' && argv[7][1] >= '0' && argv[7][1] <= '9') {   /* p<k>: punch k held from 1 s */
            c->play = 1;
            c->punch = done >= 44100u ? 1u << atoi(argv[7] + 1) : 0;
        }
        ef_render(lr, m, 1.0f);
        if (getenv("EF_AGC") && done % 11025 < m) fprintf(stderr, "%.2f ", fx.agc_gain);
        if (getenv("EF_WET") && (done + m) % 4410 < m) {   /* the wet (x level) and the send, per 0.5 s (half rate: x2 samples) */
            fprintf(stderr, "%.1f/%.1f ", 10 * log10(ref_wet_e / 2205 + 1e-15), 10 * log10(ref_send_e / 2205 + 1e-15));
            ref_wet_e = ref_send_e = 0;
        }
        for (i = 0; i < m; i++) {
            out[2 * (done + i)] = clip16(lr[2 * i] >> 8);
            out[2 * (done + i) + 1] = clip16(lr[2 * i + 1] >> 8);
        }
        done += m;
    }
    wav_write(argv[5], out, total);
    return 0;
}
