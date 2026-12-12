/* BIOSWARM port (eng/bioswarm.c) against the SDK's float bioswarm: each
 * engine played from MIDI keys, then with the ecosystem on */
#define main sdk_main
#include "../engines/sdk/examples/bioswarm/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_bioswarm;
void bioswarm_test_set(int eco_state, int drone);
static int with_eco;
static int sdk_note = -1;

static void sdk_start(int preset)
{
    cfg.engine = (uint8_t)preset;
    sync_params();
    rebuild_scale();
    eco.wind_note = 55.0f;
    if (with_eco) { eco_on = 1; eco.next_fauna = eco.next_syn = eco.next_wind = 0; }
    jt_filter(880, 220);
}
static void sdk_key(int note, int vel)
{
    if (vel) { sdk_note = note; trigger_note((float)note, (float)vel * (1.0f / 127.0f), false, 0, 0.0f, 0.0f); }
    else if (note == sdk_note) { sdk_note = -1; V.gate = 0; jt_env_gate(&V.amp_env, false); jt_env_gate(&V.artic_env, false); }
}
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { if (with_eco) bioswarm_test_set(1, 0); }

static const struct pt_ev KEYS_EV[] = {
    { 0, 55, 120 }, { 14000, 55, 0 }, { 20000, 62, 100 }, { 40000, 62, 0 }, { 48000, 48, 127 }, { 70000, 48, 0 },
};

int main(void)
{
    int fails = 0, e;
    pt_snr_len = PT_SEC / 2;
    for (e = 0; e < 4; e++) PT_CASE(fails, pt_one("bioswarm", &xeng_bioswarm, e, KEYS_EV, 6, PT_SEC * 3, 20, 0));
    with_eco = 1;
    /* the insects' clicks fall on the wraps of float phases, which drift
     * (the SDK's float sums of small steps): a sample's shift by 0.1 s */
    pt_snr_len = PT_SEC / 12;
    for (e = 0; e < 4; e++) PT_CASE(fails, pt_one("bioeco", &xeng_bioswarm, e, 0, 0, PT_SEC * 3, 20, port_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
