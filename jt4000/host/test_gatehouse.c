/* GATEHOUSE port (eng/gatehouse.c) against the SDK's float gatehouse */
#define main sdk_main
#include "../engines/sdk/examples/gatehouse/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_gatehouse;

static void sdk_start(int preset)
{
    S.beat = (uint8_t)preset;
    init_sound();
    jt_filter((uint16_t)(S.cutoff * 1000.0f), (uint16_t)(S.resonance * 1000.0f));
}
static void sdk_key(int note, int vel)                 /* the SDK's MIDI */
{
    if (!vel) return;
    float level = 0.3f + 0.7f * (float)vel / 127.0f;
    int drum = note == 35 || note == 36 ? KICK : note == 38 || note == 40 ? SNARE : note == 39 ? CLAP
             : note == 37 ? RIM : note == 41 || note == 43 ? TOM_L : note == 45 || note == 47 ? TOM_M
             : note == 48 || note == 50 ? TOM_H : note == 42 || note == 44 || note == 46 ? HAT : -1;
    if (drum >= 0) hit(drum, level);
    else { chord_on(note % 8); chord_off(note % 8); }
}
static void sdk_render(int16_t *out, int n) { render(out, n); }

int main(void)
{
    static const struct pt_ev EV[] = { {3000, 39, 100}, {9000, 60, 100}, {20000, 61, 90}, {30000, 45, 127}, {50000, 37, 80} };
    int fails = 0;
    for (int p = 0; p < 4; p++) PT_CASE(fails, pt_one("gatehouse", &xeng_gatehouse, p, EV, 5, PT_SEC * 3, 25, 0));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
