/* OVERRIDE port (eng/override.c) against the SDK's float override: each
 * source's groove, then with the auto-glitch sequencer (the pads through
 * its steps), then IWISH from MIDI notes */
#define main sdk_main
#include "../engines/sdk/examples/override/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_override;
void override_test_set(int arp, int play);
static int with_arp;
static uint8_t stack[8], count;

static void sdk_start(int preset)
{
    cfg.source = (uint8_t)preset;
    cfg.arp_on = (uint8_t)with_arp;
    init_dsp();
    sync_params();
    playing = 1;
    jt_filter(920, 80);
}
static void sdk_key(int note, int vel)
{
    int i, j;
    for (i = 0; i < count; i++) if (stack[i] == note) { for (j = i; j + 1 < count; j++) stack[j] = stack[j + 1]; count--; break; }
    if (vel && count < 8) stack[count++] = (uint8_t)note;
    midi_iwish_note = count ? (int8_t)stack[count - 1] : -1;
}
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { override_test_set(with_arp, 1); }

static const struct pt_ev IW[] = {
    { 20000, 52, 100 }, { 36000, 52, 0 }, { 44000, 59, 100 }, { 50000, 64, 100 }, { 60000, 64, 0 }, { 70000, 59, 0 },
};

int main(void)
{
    int fails = 0, s;
    /* ALIEN's pulse, NOISE's clocked LFSR and DRONE's saws ride float phases
     * in the SDK (sums of float steps, which drift): their edges land a
     * sample apart within a fraction of a second, so a short window there;
     * the glitches and IWISH are checked on ACID, FMGRID and BREAK */
    pt_snr_len = PT_SEC / 4;
    for (s = 0; s < 6; s++) PT_CASE(fails, pt_one("override", &xeng_override, s, 0, 0, PT_SEC * 3, 20, port_setup));
    with_arp = 1;
    pt_snr_len = PT_SEC;
    for (s = 0; s < 3; s++) PT_CASE(fails, pt_one("ovarp", &xeng_override, s, 0, 0, PT_SEC * 3, 20, port_setup));
    with_arp = 0;
    pt_snr_len = PT_SEC * 3;
    for (s = 0; s < 3; s++) PT_CASE(fails, pt_one("oviwish", &xeng_override, s, IW, 6, PT_SEC * 3, 20, port_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
