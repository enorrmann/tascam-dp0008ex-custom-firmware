/* Shared by the ported engines' tests: the SDK's float example (compiled in
 * with its main renamed) against the port, 32 kHz, before the analog
 * filter.  A test defines sdk_start(preset), sdk_key(note, vel) and the
 * SDK's render, then calls pt_run with its xeng and a script. */
#ifndef PORTTEST_H
#define PORTTEST_H
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <sys/wait.h>
#include "xeng.h"
#include "wav.h"

void jt_rand_reset(void);
void xh_test_render32(int16_t *out, int n);
void xh_test_filter(int *cut, int *res);
extern uint16_t sdk_cut, sdk_res;
extern uint32_t xd_seed;

#define PT_SEC 32000
struct pt_ev { int at, note, vel; };          /* at: samples */

static void sdk_start(int preset);
static void sdk_key(int note, int vel);
static void sdk_render(int16_t *out, int n);

static int16_t pt_ref[PT_SEC * 4], pt_mine[PT_SEC * 4];
static int pt_snr_len = PT_SEC / 2;           /* the SNR's window: until fixed point and float may part (a voice reused...) */

static int pt_one(const char *name, const struct xeng *e, int preset, const struct pt_ev *ev, int nev, int len,
                  double min_snr, void (*port_setup)(void))
{
    double s = 0, err = 0, ls = 0, lm = 0, snr, lev;
    int i, k, fc, fr, sc, sr, fbad = 0;
    char path[96];
    jt_rand_reset();
    sdk_start(preset);
    for (i = 0, k = 0; i < len; i += 64) {
        while (k < nev && ev[k].at <= i) { sdk_key(ev[k].note, ev[k].vel); k++; }
        sdk_render(pt_ref + i, 64);
        if (i == 32000) { sc = sdk_cut; sr = sdk_res; }
    }
    e->init(44100);
    xd_seed = 0x1234ABCD;
    e->preset(preset);
    if (port_setup) port_setup();
    for (i = 0, k = 0; i < len; i += 64) {
        while (k < nev && ev[k].at <= i) { e->post(ev[k].vel ? XC_KEY_ON : XC_KEY_OFF, ev[k].note, ev[k].vel); k++; }
        xh_test_render32(pt_mine + i, 64);
        if (i == 32000) {                       /* the analog filter's setting, 1 s in */
            xh_test_filter(&fc, &fr);
            fbad = fc - sc > 3 || sc - fc > 3 || fr - sr > 3 || sr - fr > 3;
            if (fbad) printf("  analog filter %d %d, SDK %d %d\n", fc, fr, sc, sr);
        }
    }
    for (i = 0; i < pt_snr_len && i < len; i++) { double d = pt_ref[i] - pt_mine[i]; s += (double)pt_ref[i] * pt_ref[i]; err += d * d; }
    for (i = 0; i < len; i++) { ls += (double)pt_ref[i] * pt_ref[i]; lm += (double)pt_mine[i] * pt_mine[i]; }
    snr = 10 * log10((s + 1) / (err + 1));
    lev = 10 * log10((lm + 1) / (ls + 1));
    snprintf(path, sizeof path, "out/%s_%d.wav", name, preset);
    wav_write(path, pt_mine, len, PT_SEC);
    snprintf(path, sizeof path, "out/%s_%d_sdk.wav", name, preset);
    wav_write(path, pt_ref, len, PT_SEC);
    {
        int ok = !fbad && snr >= min_snr && fabs(lev) < 1.0 && ls > 1e6 * len / 1000.0 / 1000.0;
        printf("%-10s preset %2d: first %4.2f s %5.1f dB, level %+5.2f dB (rms %5.0f) %s\n", name, preset, pt_snr_len / 32000.0, snr, lev,
               sqrt(ls / len), ok ? "ok" : "FAIL");
        fflush(stdout);
        return !ok;
    }
}

/* each case in a child: the SDK's statics start clean */
#define PT_CASE(fails, call) do { pid_t c_ = fork(); int st_; \
        if (!c_) _exit(call); waitpid(c_, &st_, 0); (fails) += !WIFEXITED(st_) || WEXITSTATUS(st_); } while (0)
#endif
