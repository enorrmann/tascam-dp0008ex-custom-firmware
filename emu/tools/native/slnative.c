/* SPDX-License-Identifier: GPL-3.0-only
 * emu/tools/native/slnative: SLOOP's port (sloop/port/sloop.c, the C models of its EMAC loops) built for the PC,
 * driven through the API exactly as out/slbench drives the firmware on the emulated chip: sl_init, sl_samples_set,
 * sl_select + sl_sound_load per part, the keys down at block 2 (and up / down again with -r), sl_render + sl_post 32
 * frames a block. Its WAV and slbench -W's must be the same samples (tools/native/cmp.sh): the emulator then ran the
 * firmware's render as the chip does (the boot check proves the chip's EMAC loops give the C models' words).
 *
 *   slnative [-n keys] [-w warm] [-b blocks] [-r R] -W out.wav "SOUND" [more, one part each]
 */
#ifndef SMP_BIN
#define SMP_BIN "../sloop/build/gen/SAMPLES.BIN"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../port/sloop.c"

static void wav_hdr(FILE *f, uint32_t frames)
{
    uint32_t h[11] = {0x46464952, 36 + frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, 22050, 22050 * 4, 0x00100004,
                      0x61746164, frames * 4};
    fwrite(h, 4, 11, f);
}

int main(int argc, char **argv)
{
    static const int KEYS[8] = {7, 11, 14, 18, 9, 12, 16, 19};
    const char *sounds[3] = {0, 0, 0}, *wav = 0, *smp_path = SMP_BIN;
    int nsounds = 0, nkeys = 3, warm = 300, blocks = 300, retrig = 0, a, i, blk;
    static uint8_t smp[0x180000];
    FILE *f, *wf;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-n") && a + 1 < argc) nkeys = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-w") && a + 1 < argc) warm = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-b") && a + 1 < argc) blocks = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-r") && a + 1 < argc) retrig = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-W") && a + 1 < argc) wav = argv[++a];
        else if (!strcmp(argv[a], "-s") && a + 1 < argc) smp_path = argv[++a];
        else if (argv[a][0] != '-' && nsounds < 3) sounds[nsounds++] = argv[a];
        else { fprintf(stderr, "slnative: bad argument %s\n", argv[a]); return 2; }
    }
    sl_init();
    if ((f = fopen(smp_path, "rb"))) {
        if (fread(smp, 1, sizeof smp, f)) sl_samples_set(smp), sl_pcm_build(malloc(sl_pcm_len()));   /* (GRAIN: as slbench) */
        fclose(f);
    }
    for (i = 0; i < nsounds; i++) {
        int n = sl_sound_n(), k, found = -1;
        for (k = 0; k < n && found < 0; k++) {
            char full[90];
            snprintf(full, sizeof full, "%s:%s", sl_sound_kind(k), sl_sound_name(k));
            if (!strcasecmp(sounds[i], sl_sound_name(k)) || !strcasecmp(sounds[i], full)) found = k;
        }
        if (found < 0) { fprintf(stderr, "slnative: no sound \"%s\"\n", sounds[i]); return 2; }
        sl_select(i);
        sl_sound_load(i, found);
        sl_poll();
    }
    wf = wav ? fopen(wav, "wb") : 0;
    if (wf) wav_hdr(wf, (uint32_t)(warm + blocks) * 32u);
    for (blk = 0; blk < warm + blocks; blk++) {
        static int32_t lr[64], send[64], aux[32];
        int p, k;
        if (blk == 2 || (retrig > 1 && blk > 2 && blk % retrig == 1))
            for (p = 0; p < nsounds; p++) {
                sl_select(p);
                for (k = 0; k < nkeys && k < 8; k++) sl_key(KEYS[k], 1);
            }
        if (retrig > 1 && blk > 2 && blk % retrig == 0)
            for (p = 0; p < nsounds; p++) {
                sl_select(p);
                for (k = 0; k < nkeys && k < 8; k++) sl_key(KEYS[k], 0);
            }
        sl_render(lr, send, aux, 32);             /* (kernel 1.58: aux, the chorus send) */
        sl_post(lr, 32);
        if (wf)
            for (k = 0; k < 64; k++) {
                int32_t v = lr[k] >> 8;
                int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
                fwrite(&s, 2, 1, wf);
            }
    }
    if (wf) fclose(wf);
    return 0;
}
