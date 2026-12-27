/* SPDX-License-Identifier: MIT
 * What AUTO (dsplib/sedit.c se_auto) says of WAV files on the PC.  README.md.
 *   auto [-n] [-b BPM] [-l MS] [-t MS] [-c MS] FILE.WAV ...      -n: the name not looked at; the song's tempo, 120; the file made worse first: silence (with a
 *                                                          little noise) before it, the loop going on after its end, its end cut */
#include "wav.h"
#include "sedit.h"
static wav_t W;
static void worse(uint32_t l, uint32_t t, uint32_t c)
{
    uint32_t n = W.n - c, i, *x = malloc((l + n + t) * 4u + 4);
    for (i = 0; i < l + n + t; i++) x[i] = i < l ? (uint32_t)(rand() % 9 - 4) << 16 | ((uint32_t)(rand() % 9 - 4) & 0xffff) : W.x[(i - l) % W.n];
    free(W.x), W.x = x, W.n = l + n + t;
}
static int get(void *c, uint32_t pos, uint32_t n, uint32_t *d) { (void)c; memcpy(d, W.x + pos, n * 4u); return 0; }
int main(int c, char **v)
{
    static se_blk_t blk[SE_BLKS];
    static uint32_t work[SE_WORK / 4];
    static se_t e;
    uint32_t bpm = 1200, lead = 0, tail = 0, cut = 0, names = 1;
    int i;
    for (i = 1; i < c; i++) {
        se_src_t s = { get, 0, 0, 0 };
        se_par_t p;
        int r;
        uint32_t t;
        if (!strcmp(v[i], "-b") && i + 1 < c) { bpm = (uint32_t)(atof(v[++i]) * 10); continue; }
        if (!strcmp(v[i], "-n")) { names = 0; continue; }
        if (v[i][0] == '-' && strchr("ltc", v[i][1]) && !v[i][2] && i + 1 < c) {
            uint32_t *o = v[i][1] == 'l' ? &lead : v[i][1] == 't' ? &tail : &cut;
            *o = (uint32_t)atoi(v[++i]);
            continue;
        }
        if (wav_load(v[i], &W)) { printf("%s: not read\n", v[i]); continue; }
        worse(lead * W.rate / 1000, tail * W.rate / 1000, cut * W.rate / 1000);
        s.frames = W.n, s.rate = W.rate;
        se_open(&e, &s, blk, SE_BLKS);
        while (se_scan(&e, 8192) > 0) ;
        se_defaults(&p, W.n, 1);
        r = se_auto(&e, &p, bpm, names ? se_name_bpm10(strrchr(v[i], '/') ? strrchr(v[i], '/') : v[i]) : 0, 4, work);
        t = se_bpm10(W.rate, 4, p.bars, (uint32_t)(p.b - p.a));
        printf("%s: %s %u.%u BPM %u bars, %.4f .. %.4f s of %.4f (conf %u)\n", v[i], r ? "found" : "no beat", t / 10, t % 10, p.bars,
               p.a / (double)W.rate, p.b / (double)W.rate, W.n / (double)W.rate, e.conf);
        free(W.x);
    }
    return 0;
}
