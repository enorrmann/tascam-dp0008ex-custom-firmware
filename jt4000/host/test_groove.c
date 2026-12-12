/* GROOVE port (eng/groove.c) against the SDK's float groove: each factory
 * pattern playing at the sounds of power on */
#define main sdk_main
#include "../engines/sdk/examples/groove/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_groove;

static void sdk_start(int preset)
{
    factory();
    for (int i = 0; i < TRACKS; i++) use_sound(i, 0);
    jt_tape_init(&tape, tape_buf, TAPE);
    jt_lpc_init(&vox, LPC_SIN, LPC_GAIN);
    jt_filter(1000, 0);
    pattern = preset;
    playing = true;
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { xeng_groove.post(XC_PLAY, 0, 0); }

int main(void)
{
    int fails = 0;
    pt_snr_len = PT_SEC;
    for (int p = 0; p < 6; p++) PT_CASE(fails, pt_one("groove", &xeng_groove, p, 0, 0, PT_SEC * 3, 20, port_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
