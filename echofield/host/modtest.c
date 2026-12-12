/* the DSP module alone at 22 050 Hz: a sine burst in, the return out (WAV at 22 050 Hz)
 *   modtest <out.wav> <hz> [id=value ...]  (ids: the module's parameter numbers) */
#include "common.h"
#include "fxapi.h"
char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module;
static uint32_t ua, ub;
static void *al(uint32_t n) { n = (n + 3) & ~3u; if (ub + n <= 17408) { ub += n; return calloc(1, n); } if (ua + n <= 73728) { ua += n; return calloc(1, n); } return 0; }
static uint32_t av(void) { return 73728 - ua; }
int main(int argc, char **argv)
{
    struct fx_host h = {0};
    uint32_t i, N = 22050 * 4;
    int16_t *o = calloc(N, 4);
    double hz = atof(argv[2]), ph = 0;
    int k;
    h.fs = 22050; h.div = 2; h.alloc = al; h.avail = av;
    if (fx_module.init(&h)) return 1;
    for (k = 3; k < argc; k++) fx_module.set_param((uint32_t)atoi(argv[k]), atoi(strchr(argv[k], '=') + 1));
    for (i = 0; i < N; i++) {
        int32_t io[2];
        int32_t x = i < 22050 / 2 ? (int32_t)(8000 * __builtin_sin(ph)) : 0;
        ph += 2 * 3.14159265 * hz / 22050;
        io[0] = io[1] = x;
        fx_module.process(io, io, 1);
        o[2 * i] = clip16(io[0]); o[2 * i + 1] = clip16(io[1]);
    }
    { FILE *f = fopen(argv[1], "wb"); uint32_t v, n = N * 4; uint16_t a[2];
      fwrite("RIFF", 1, 4, f); v = 36 + n; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
      a[0] = 1; a[1] = 2; fwrite(a, 2, 2, f); v = 22050; fwrite(&v, 4, 1, f); v = 22050 * 4; fwrite(&v, 4, 1, f);
      a[0] = 4; a[1] = 16; fwrite(a, 2, 2, f); fwrite("data", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(o, 4, N, f); fclose(f); }
    return 0;
}
