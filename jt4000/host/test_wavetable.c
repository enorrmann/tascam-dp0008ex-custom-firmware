/* WAVETABLE port (eng/wavetable.c) against the SDK's float wavetable */
#define main sdk_main
#include "../engines/sdk/examples/wavetable/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_wavetable;
void wavetable_test_arp(uint32_t step);
static void same_tempo(void) { wavetable_test_arp(P.arp_step_samples); }

static void sdk_start(int preset)
{
    for (int i = 0; i < VOICES; i++) voice[i].key = -1;
    arp.sounding = -1;
    jt_tape_init(&tape, tape_buf, TAPE_N);
    load_preset(preset);
}
static void sdk_key(int note, int vel) { if (vel) note_on(note, vel); else note_off(note); }
static void sdk_render(int16_t *out, int n) { render(out, n); }

int main(void)
{
    static const struct pt_ev EV[] = {
        {0, 48, 100}, {0, 55, 90}, {0, 60, 110}, {6400, 64, 80}, {32000, 48, 0}, {32000, 55, 0}, {32000, 60, 0},
        {32000, 64, 0}, {48000, 72, 100}, {64000, 72, 0},
    };
    int fails = 0;
    for (int p = 0; p < 8; p++) {
        pt_snr_len = PRESETS[p].p.arp_mode ? 7000 : PT_SEC / 2;     /* the arp reuses a voice: its phase where it stopped */
        PT_CASE(fails, pt_one("wavetable", &xeng_wavetable, p, EV, 10, PT_SEC * 3, 25, same_tempo));
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
