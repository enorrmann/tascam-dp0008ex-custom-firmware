/* ACID2 (eng/acid2.c) on the PC, 32 kHz straight from its render: each
 * factory pattern in full (WAVs to hear) and each part alone (bass 1, bass 2,
 * kick, snare, hats: each must sound, where the pattern has it); the snare's
 * pitch must follow "snare tune" and its length "snare len".  No reference
 * (ACID2 is not an SDK example): levels and sanity only. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include "xeng.h"
#include "xhost.h"
#include "wav.h"

extern const struct xeng xeng_acid2;
void xh_test_render32(int16_t *out, int n);
void acid2_test_step(int p, int s, uint8_t *b, int set);
void acid2_test_random(uint32_t seed, int part);
void acid2_test_state(int32_t *o);
#define SR 32000
#define N (SR * 4)
static int16_t buf[N];

static int vidx(const char *name)                  /* a value by its row's name */
{
    const struct xeng *e = &xeng_acid2;
    for (int p = 0; p < e->npages; p++)
        for (int i = 0; i < e->pages[p].n; i++)
            if (e->pages[p].items && !strcmp(e->pages[p].items[i].name, name)) return e->pages[p].items[i].idx;
    fprintf(stderr, "no value %s\n", name);
    exit(2);
}

static void setv(const char *name, int v) { xeng_acid2.vals[vidx(name)] = (int16_t)v; }

/* the pattern from the start, the parts not in solo muted (solo 0: all) */
static void run(int pat, const char *solo, int n)
{
    static const char *const MUTES[5] = { "bass1 mute", "bass2 mute", "kick mute", "snare mute", "hat mute" };
    static const char *const PART[5] = { "bass1", "bass2", "kick", "snare", "hat" };
    xeng_acid2.init(44100);
    setv("pattern", pat);
    xeng_acid2.apply();
    for (int k = 0; k < 5; k++) setv(MUTES[k], solo && strcmp(solo, PART[k]));
    setv("play", 1);
    xeng_acid2.apply();
    for (int i = 0; i < n; i += 64) xh_test_render32(buf + i, 64);
}

static double rms(int n) { double s = 0; for (int i = 0; i < n; i++) s += (double)buf[i] * buf[i]; return sqrt(s / n); }
static int peak(int n) { int m = 0; for (int i = 0; i < n; i++) if (abs(buf[i]) > m) m = abs(buf[i]); return m; }

/* the snare alone, one hit (pattern 1 has one on step 5): its pitch from the zero crossings of the
 * first 15 ms after the hit, its length: when it falls 40 dB under its peak */
static void snare_hit(int tune, int len, double *hz, double *ms)
{
    int i, s0 = -1, z = 0, pk = 0, end = 0;
    xeng_acid2.init(44100);
    setv("snare tune", tune);
    setv("snare len", len);
    setv("snare tone", 0);                          /* the tones, little noise */
    xeng_acid2.apply();
    for (int k = 0; k < 5; k++) setv((const char *[]){ "bass1 mute", "bass2 mute", "kick mute", "snare mute", "hat mute" }[k], k != 3);
    setv("play", 1);
    setv("tempo", 120);
    xeng_acid2.apply();
    for (i = 0; i < SR; i += 64) xh_test_render32(buf + i, 64);
    for (i = 0; i < SR && s0 < 0; i++) if (abs(buf[i]) > 300) s0 = i;
    for (i = s0 + 32; i < s0 + SR * 15 / 1000; i++) z += (buf[i - 1] < 0) != (buf[i] < 0);
    for (i = s0; i < s0 + SR / 2 && i < SR; i++) if (abs(buf[i]) > pk) pk = abs(buf[i]);
    for (i = s0; i < s0 + SR / 2 && i < SR; i++) if (abs(buf[i]) > pk / 100) end = i;
    *hz = z / 2.0 / ((SR * 15 / 1000 - 32) / (double)SR);
    *ms = (end - s0) * 1000.0 / SR;
}

int main(void)
{
    int fails = 0;
    char path[64];
    for (int p = 0; p < 8; p++) {
        double r[6];
        static const char *const SOLO[6] = { 0, "bass1", "bass2", "kick", "snare", "hat" };
        int pk = 0;
        for (int k = 0; k < 6; k++) {
            run(p, SOLO[k], N);
            r[k] = rms(N);
            if (!k) {
                pk = peak(N);
                snprintf(path, sizeof path, "out/acid2_p%d.wav", p + 1);
                wav_write(path, buf, N, SR);
            }
        }
        int bad = pk < 4000 || r[0] < 1500;
        for (int k = 1; k < 6; k++) bad |= r[k] < 150;            /* every factory pattern has every part */
        printf("pattern %d: rms %5.0f peak %5d | bass1 %5.0f bass2 %5.0f kick %5.0f snare %5.0f hat %5.0f %s\n",
               p + 1, r[0], pk, r[1], r[2], r[3], r[4], r[5], bad ? "FAIL" : "ok");
        fails += bad;
    }
    {
        double h0, h1, l0, l1, m0, m1;
        snare_hit(0, 40, &h0, &m0);
        snprintf(path, sizeof path, "out/acid2_snare_lo.wav"); wav_write(path, buf, SR, SR);
        snare_hit(100, 40, &h1, &m1);
        snprintf(path, sizeof path, "out/acid2_snare_hi.wav"); wav_write(path, buf, SR, SR);
        snare_hit(50, 0, &h0, &l0);
        snare_hit(50, 100, &h0, &l1);
        snare_hit(0, 40, &h0, &m0);
        int bad = !(h1 > h0 * 1.8) || !(l1 > l0 * 2);
        printf("snare: tune 0 %3.0f Hz, tune 100 %3.0f Hz | len 0 %3.0f ms, len 100 %3.0f ms %s\n", h0, h1, l0, l1,
               bad ? "FAIL" : "ok");
        fails += bad;
    }
    {   /* the glide: bass 1 alone, C sliding into the C an octave up: 90 % of the way within 60 ms */
        uint8_t b[9];
        int32_t st[9];
        int k, at = -1;
        xeng_acid2.init(44100);
        for (k = 0; k < 16; k++) { memset(b, 0, 9); acid2_test_step(0, k, b, 1); }
        memset(b, 0, 9); b[2] = 0x10 | 0x40; acid2_test_step(0, 0, b, 1);   /* note C, gate + slide */
        memset(b, 0, 9); b[0] = 12; b[2] = 0x10; acid2_test_step(0, 1, b, 1);
        setv("bass2 mute", 1); setv("tempo", 120); setv("play", 1);
        xeng_acid2.apply();
        for (k = 0; k < 120; k++) {
            xh_test_render32(buf, 64);
            acid2_test_state(st);
            if (k > 62 && at < 0 && st[0] > 65536.0 * (65.41 + 0.9 * 65.41)) at = k;   /* step 2 at block 63 */
        }
        double ms = (at - 62) * 64 * 1000.0 / SR;
        int bad = at < 0 || ms > 60;
        printf("glide: C1 -> C2, 90 %% in %.0f ms, at the end %.1f Hz %s\n", ms, st[0] / 65536.0, bad ? "FAIL" : "ok");
        fails += bad;
    }
    {   /* the random lines' slides: into a note of another pitch (else no glide to hear), per bar */
        double a[2] = { 0, 0 };
        uint8_t b[9], c[9];
        for (int k = 0; k < 500; k++) {
            acid2_test_random(0x1234567u * (uint32_t)k + 99, 3);
            for (int l = 0; l < 2; l++)
                for (int s = 0; s < 16; s++) {
                    acid2_test_step(0, s, b, 0);
                    acid2_test_step(0, (s + 1) & 15, c, 0);
                    int pb = b[l] + (b[4 + l] & 1 ? 12 : 0) - (b[4 + l] & 2 ? 12 : 0);
                    int pc = c[l] + (c[4 + l] & 1 ? 12 : 0) - (c[4 + l] & 2 ? 12 : 0);
                    a[l] += (b[2 + l] & 0x50) == 0x50 && (c[2 + l] & 0x10) && pb != pc;
                }
        }
        int bad = a[0] / 500 < 2.0 || a[1] / 500 < 0.8;
        printf("random lines: %.2f / %.2f audible slides per bar (line 1 / 2) %s\n", a[0] / 500, a[1] / 500, bad ? "FAIL" : "ok");
        fails += bad;
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
