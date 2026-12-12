/* ACID port (eng/acid.c) against the SDK's float acid, 32 kHz, before the
 * analog filter: each factory pattern at a few bass sounds */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#define main sdk_main
#include "../engines/sdk/examples/acid/main.c"
#undef main
#include "xeng.h"
#include "xhost.h"
#include "wav.h"

extern const struct xeng xeng_acid;
void jt_rand_reset(void);
static int16_t ref[32000 * 4], mine[32000 * 4];
#define N (32000 * 4)

/* the port's 32 kHz blocks, straight from its render (no resampling) */
void xh_test_render32(int16_t *out, int n);

static int one(int pat, int snd, int tr)
{
    double s = 0, e = 0, ls = 0, lm = 0;
    int i;
    /* SDK */
    jt_rand_reset();
    reset_all();
    jt_tape_init(&tape, tape_buf, TAPE);
    memset(&bass, 0, sizeof bass); bass.osc.wave = JT_WAVE_SAW;
    memset(&kick, 0, sizeof kick); memset(&hat, 0, sizeof hat);
    seq.left = 0; seq.step = -1;
    for (int p = 0; p < PATTERNS; p++) choose_sound(p, snd);
    use_sound(0);
    pattern = pat;
    transpose = tr;
    use_sound(pattern);
    playing = true;
    for (i = 0; i < N; i += 64) render(ref + i, 64);
    /* port */
    xeng_acid.init(44100);
    xeng_acid.vals[17] = (int16_t)pat;                 /* V_PAT */
    xeng_acid.apply();
    xeng_acid.preset(snd);
    xeng_acid.vals[20] = (int16_t)tr;                  /* V_TRANS */
    xeng_acid.vals[16] = 1;                            /* V_PLAY */
    xeng_acid.apply();
    for (i = 0; i < N; i += 64) xh_test_render32(mine + i, 64);
    for (i = 0; i < 32000 / 2; i++) { double d = ref[i] - mine[i]; s += (double)ref[i] * ref[i]; e += d * d; }
    for (i = 0; i < N; i++) { ls += (double)ref[i] * ref[i]; lm += (double)mine[i] * mine[i]; }
    double snr = 10 * log10(s / (e + 1)), lev = 10 * log10((lm + 1) / (ls + 1));
    char path[64];
    snprintf(path, sizeof path, "out/acid_p%d_s%d.wav", pat, snd);
    wav_write(path, mine, N, 32000);
    snprintf(path, sizeof path, "out/acid_p%d_s%d_sdk.wav", pat, snd);
    wav_write(path, ref, N, 32000);
    int ok = snr >= 20 && fabs(lev) < 1.0;
    printf("pattern %d sound %2d tr %+d: first 0.5 s %5.1f dB, level %+5.2f dB %s\n", pat + 1, snd + 1, tr, snr, lev, ok ? "ok" : "FAIL");
    fflush(stdout);
    return !ok;
}

int main(void)
{
    int fails = 0;
    static const int SND[] = { 0, 1, 2, 5, 9, 15 };
    for (int p = 0; p < 8; p++)
        for (unsigned k = 0; k < sizeof SND / sizeof SND[0]; k++) {
            if (k > 1 && p > 1) continue;
            pid_t c = fork();
            if (!c) _exit(one(p, SND[k], p == 3 ? 5 : 0));
            int st;
            waitpid(c, &st, 0);
            fails += !WIFEXITED(st) || WEXITSTATUS(st);
        }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
