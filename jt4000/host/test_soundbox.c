/* SOUNDBOX port (eng/soundbox.c) against the SDK's float soundbox */
#define main sdk_main
#include "../engines/sdk/examples/soundbox/main.c"
#undef main
#include "porttest.h"
void intro(void) {}
extern const struct xeng xeng_soundbox;
static int space;                                  /* case: the space knob (grains past 0.5) */

static void sdk_start(int preset)
{
    jt_tape_init(&tape, tape_buf, TAPE);
    for (int i = 0; i < VOICES; i++) voice[i].key = -1;
    P.scale = SCALES[preset];
    knob[SPACE][0] = space / 100.0f;
    apply();
    jt_filter((uint16_t)(knob[COLOUR][0] * 1000.0f), (uint16_t)(knob[COLOUR][1] * 1000.0f));
}
static void sdk_key(int note, int vel) { if (vel) { note_on(note, vel); P.home = (uint8_t)note; } else note_off(note); }
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { xeng_soundbox.vals[10] = (int16_t)space; xeng_soundbox.apply(); }

int main(void)
{
    static const struct pt_ev EV[] = { {0, 60, 100}, {16000, 60, 0}, {40000, 67, 90}, {60000, 67, 0} };
    int fails = 0;
    for (int p = 0; p < 8; p++) {
        space = p & 1 ? 85 : 50;
        PT_CASE(fails, pt_one("soundbox", &xeng_soundbox, p, EV, 4, PT_SEC * 3, 25, port_setup));
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
