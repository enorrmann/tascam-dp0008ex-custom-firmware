#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

#include "plat.h"       /* (the port's: cfint.h, sl_ep) */
#include "phys_dsp.c"   /* (-I../port -I../core, -DFS=...: see the Makefile) */
static px_string_t S;
int main(int c, char **v)
{
    double fs = atof(v[1]), hz = atof(v[2]);
    int32_t st = atoi(v[3]) * 516, br = atoi(v[4]) * 516, dm = atoi(v[5]) * 516, ac = atoi(v[6]) * 516;
    uint32_t f = (uint32_t)(hz / fs * 4294967296.0), i, k;
    int32_t ax[32], y[32];
    double E[10] = {0}; int sd;
    for (sd = 0; sd < 40; sd++) {
    memset(&S, 0, sizeof S); S.rng = 1234567 + sd * 7919; S.trig = 1; S.src = 1u << 30;
    for (k = 0; k < 10; k++) {
        double e = 0; uint32_t nb = (uint32_t)(fs * 0.1 / 32);
        for (i = 0; i < nb; i++) {
            px_string_blk_t B; uint32_t j;
            px_string_block(&B, &S, f, st, br, dm, ac, 0, 0);
            if (k == 0 && i == 0 && getenv("DBG")) printf("G %.5f dl %.3f ap %.3f mn %.3f apg %.4f curved %d src %.4f\n", B.G / 1073741824.0, B.dl / 65536.0, B.ap / 65536.0, B.mn / 65536.0, B.ap_gain / 1073741824.0, B.curved, B.src_ratio / 1073741824.0);
            px_string_excite(&B, &S, ax, 32);
            px_string_run(&B, &S, ax, y, 32);
            for (j = 0; j < 32; j++) { static double lp; lp += (y[j] - lp) * (250.0 / fs); e += (y[j] - lp) * (y[j] - lp); }
            if (getenv("DUMP")) fwrite(y, 4, 32, stderr);
        }
        E[k] += e / (nb * 32) / (1 << 20) / (1 << 20);
    }
    }
    for (k = 0; k < 10; k++) printf("%6.1f ", 10 * log10(E[k] / 40 + 1e-12));
    printf("\n");
}
