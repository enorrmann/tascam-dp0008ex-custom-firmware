/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX, PC test: the port's core (port/sloop.c at 22.05 kHz) and the DSP module (dspfx/sloopfx.c)
 * through a model of the kernel's half-rate path (the dry at half level, the sends to the module, its return mixed
 * at x 1 (dspfx_return 127), then sl_post), to a WAV at 22 050 Hz.  The same scenario as SLOOP's tests/hostsim.c
 * (one part, C4 E4 G4 over 2 s, keys held, drums), so the two can be compared (cmp.py).
 *
 *   sltest ENGINE PRESET MONO OUT.wav        env: SECS=n, CHORD=k, DRUMS=1, KIT=k, PRESET=1, SENDS=c,d,r, BENCH=1,
 *                                            NOFX=1 (no DSP module: the dry only), LEVEL=l (part 1),
 *                                            PSET=id:v,... (part 1's parameters, after the preset), PDUMP=1 (print them),
 *                                            NPRESETS=1 (print the engine's preset count, render nothing),
 *                                            VCAP=cycles (the CPU guard's voice budget, sl_vcap: voices given up at the
 *                                            note-on), VTRACE=1 (voices, their cost and the kills every 0.1 s, stderr)
 * Built with SLOOP's 44.1 kHz tables (out/sltest44, -DSL_FS=44100u) it renders the port's core at SLOOP's rate.
 */
#ifndef SMP_BIN
#define SMP_BIN "../build/gen/SAMPLES.BIN"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../port/sloop.c"
#include "fxsim.h"

extern const struct fx_module fx_module;
static struct fx_sim sim;                                          /* the DSP runtime's host (fxsim.h) */
#define aux sim.aux                                                /* host->aux */

static void wav_hdr(FILE *f, uint32_t frames, uint32_t sr)
{
    uint32_t v;
    uint16_t a = 1, ch = 2, ba = 4, bits = 16;
    uint32_t br = sr * 4;
    fwrite("RIFF", 1, 4, f); v = 36 + frames * 4; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    fwrite(&a, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); v = frames * 4; fwrite(&v, 4, 1, f);
}

static void preset_on(track_t *t, uint32_t e, uint32_t pi)    /* hostsim.c host_preset */
{
    static const uint8_t FX_DEF[4] = {0, 24, 28, 36};
    const preset_t *p = &ENGINES[e]->presets[pi % ENGINES[e]->npresets];
    uint32_t i;
    t->eng_req = t->engine = (uint8_t)e;
    t->preset = (uint8_t)(pi % ENGINES[e]->npresets);
    for (i = 0; i < 8u; i++) t->p[P_E0 + i] = p->e[i];
    t->p[P_ATK] = p->env[0]; t->p[P_DEC] = p->env[1]; t->p[P_SUS] = p->env[2]; t->p[P_REL] = p->env[3];
    t->p[P_ED_FLT] = p->fenv;
    t->p[P_ED_FX] = preset_trim(e, pi % ENGINES[e]->npresets);
    t->p[P_VOICE] = p->mono ? V_LEGATO : V_POLY;
    for (i = 0; i < 4u; i++) {
        t->p[P_DIST + i] = (int16_t)(p->fx[i] ? p->fx[i] - 1 : FX_DEF[i]);
        t->p[P_AMODE + i] = (int16_t)(p->arp[i] ? p->arp[i] - 1 : TP[P_AMODE + i].def);
    }
    preset_extras(t->p, p);
    fm6_track_loaded(t);
}

static int32_t fxp_sent[FXP_N];
static void fx_update(void)                     /* ui/app.c fx_poll: the parameters the main CPU computes */
{
    int32_t v[FXP_N];
    uint32_t k;
    fx_dsp_params(v, 2);
    for (k = 0; k < FXP_N; k++)
        if (v[k] != fxp_sent[k]) {
            fxp_sent[k] = v[k];
            fx_module.set_param(k, v[k]);
        }
}

static int clamp16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

int main(int argc, char **argv)
{
    int eng = argc > 1 ? atoi(argv[1]) : 0, preset = argc > 2 ? atoi(argv[2]) : 4, mono = argc > 3 ? atoi(argv[3]) : 1;
    const char *out = argc > 4 ? argv[4] : "out.wav";
    uint32_t frames = FS * 2u, f, i, nk = 0, n;
    FILE *w, *sf;
    static uint8_t *smp;
    int nofx = getenv("NOFX") != 0;
    clock_t c0;
    uint32_t part = getenv("PART") ? (uint32_t)atoi(getenv("PART")) % NPART : 0u;   /* PART=n: the part that plays */
    track_t *inst = &trk[part];
    if (getenv("NPRESETS")) { printf("%u\n", ENGINES[eng % NENGINES]->npresets); return 0; }
    if (getenv("SECS")) frames = FS * (uint32_t)atoi(getenv("SECS"));
    if (getenv("CHORD")) nk = atoi(getenv("CHORD")) > 4 ? (uint32_t)atoi(getenv("CHORD")) : 4u;
    smp = calloc(1, SMP_DATA_LEN + 16);
    sf = fopen(getenv("SMP") ? getenv("SMP") : SMP_BIN, "rb");
    if (!sf || fread(smp, 1, SMP_DATA_LEN, sf) != SMP_DATA_LEN) { fprintf(stderr, "no SAMPLES.BIN\n"); return 1; }
    fclose(sf);
    sl_init();
    sl_samples_set(smp);
    sl_pcm_build(malloc(sl_pcm_len()));                 /* (GRAIN's decoded samples, as ui/app.c samples_load) */
    fx_sim_init(&sim, 2);
    if (fx_module.init(&sim.h)) { fprintf(stderr, "module init\n"); return 1; }
    /* as hostsim: part 1 alone, the engine's preset; the other parts silent */
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (i = 0; i < NTRK; i++) trk[i].p[P_MUTE] = (int16_t)(i != part);
    if (getenv("DRUMS")) trk[TRK_DRUM].p[P_MUTE] = 0;
    TDRUM->p[P_E0] = (int16_t)(getenv("KIT") ? atoi(getenv("KIT")) : 0);   /* (hostsim: the drum track's default, 0) */
    for (i = 0; i < P_E0; i++) inst->p[i] = TP[i].def;
    inst->eng_req = inst->engine = (uint8_t)eng;
    for (i = 0; i < 8; i++) inst->p[P_E0 + i] = ENGINES[eng]->edit[i].def;
    if (ENGINES[eng]->npresets) {
        const preset_t *p = &ENGINES[eng]->presets[preset % ENGINES[eng]->npresets];
        for (i = 0; i < 8; i++) inst->p[P_E0 + i] = p->e[i];
        inst->p[P_ATK] = p->env[0]; inst->p[P_DEC] = p->env[1];
        inst->p[P_SUS] = p->env[2]; inst->p[P_REL] = p->env[3]; inst->p[P_ED_FLT] = p->fenv;
        preset_extras(inst->p, p);
    }
    fm6_track_loaded(inst);
    inst->p[P_VOICE] = (int16_t)mono;
    inst->p[P_CHOR] = 24; inst->p[P_DLY] = 28; inst->p[P_REV] = 36;
    if (getenv("PRESET")) preset_on(inst, (uint32_t)eng, (uint32_t)preset);
    if (getenv("SENDS")) sscanf(getenv("SENDS"), "%hd,%hd,%hd", &inst->p[P_CHOR], &inst->p[P_DLY], &inst->p[P_REV]);
    if (getenv("PSET")) {                               /* PSET=id:value,... (as hostsim) */
        const char *q = getenv("PSET");
        int id, val, k;
        while (sscanf(q, "%d:%d%n", &id, &val, &k) == 2) {
            if (id >= 0 && id < P_COUNT) inst->p[id] = (int16_t)val;
            q += k;
            if (*q == ',') q++;
        }
    }
    if (getenv("PDUMP")) { for (i = 0; i < P_COUNT; i++) printf("%u:%d,", i, inst->p[i]); printf("\n"); }
    song.sel = (uint8_t)part;
    song.master_q12 = 4096;
    if (getenv("VCAP")) sl_vcap((uint32_t)atoi(getenv("VCAP")));
    w = fopen(out, "wb");
    wav_hdr(w, frames, FS);
    c0 = clock();
    for (f = 0; f < frames; f += n) {
        int32_t lr[2 * CTL], send[2 * CTL], ret[2 * CTL], cho[CTL];
        uint32_t fp = f % (2u * FS);
        n = CTL;
        {   /* hostsim: C4 0.1-0.5 s, E4 0.45-0.8 s, G4 0.9-1.2 s */
            uint32_t k = 0;
            if (fp > FS / 10 && fp < FS / 2) k |= 1u << 7;
            if (fp > FS * 45 / 100 && fp < FS * 8 / 10) k |= 1u << 11;
            if (fp > FS * 9 / 10 && fp < FS * 12 / 10) k |= 1u << 14;
            fm1_in.notes = k;
        }
        if (nk) {
            static const uint8_t K[8] = {7, 11, 14, 18, 9, 12, 16, 19};
            uint32_t k2 = 0, k;
            for (k = 0; k < nk && k < 8u; k++) k2 |= 1u << K[k];
            fm1_in.notes = (fp > FS / 10 && fp < FS * 3 / 2) ? k2 : 0;
        }
        if (getenv("DRUMS") && fp % (FS / 4u) < CTL)
            drum_on(fp % (FS / 2u) < CTL ? 36u : (fp / (FS / 4u)) % 4u == 3u ? 38u : 42u, 100u);
        if (getenv("LEVEL")) inst->p[P_LEVEL] = (int16_t)atoi(getenv("LEVEL"));
        fx_update();
        sl_render(lr, send, cho, n);
        for (i = 0; i < 2 * n; i++) send[i] >>= 8;                /* the 16-bit link */
        for (i = 0; i < n; i++) aux[i] = cho[i] >> 8;             /* the third send (FXH_MUX): host->aux */
        if (!nofx) {
            fx_module.process(send, ret, n);
            for (i = 0; i < 2 * n; i++) lr[i] += (clamp16(ret[i]) * 32766) >> 7;   /* dspfx_return(127): 127 * 258 */
        }
        sl_post(lr, n);
        if (getenv("VTRACE") && f % (FS / 10u) < n)
            fprintf(stderr, "%5.2f s  voices %u  cost %u  kills %u\n", (double)f / FS, (unsigned)voices_busy(),
                    (unsigned)voices_cost(), (unsigned)voice_kills);
        for (i = 0; i < 2 * n; i++) {
            int16_t s = (int16_t)clamp16(lr[i] >> 8);
            fwrite(&s, 2, 1, w);
        }
    }
    if (getenv("BENCH"))
        fprintf(stderr, "%.1f s in %.1f ms\n", (double)frames / FS, (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC);
    fclose(w);
    return 0;
}
