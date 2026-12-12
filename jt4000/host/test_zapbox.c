/* ZAPBOX port (eng/zapbox.c) against the SDK's float zapbox: each engine
 * played from MIDI keys (GOA notes), then the chatter in each style (env to
 * filter off there: the chatter parts early, and the level with it) */
#define main sdk_main
#include "../engines/sdk/examples/zapbox/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_zapbox;
void zapbox_test_set(int goa, int chatter, int style);
static int chat_style = -1;
static uint32_t sdk_blocks;

static void sdk_start(int preset)
{
    apply_engine_defaults(preset);
    if (chat_style >= 0) { cfg.chat_style = (uint8_t)chat_style; cfg.env_to_af = 0; sync_params(); arp_on = 1; chat.step = 0; chat.step_left = 0; }
    jt_filter(920, 140);
}
static void sdk_key(int note, int vel)
{
    if (vel) trigger_goa_note((float)note, (float)vel * (1.0f / 127.0f), true);
    else if (V.active && V.midi_note == note) { V.held = 0; V.stage = 3; }
}
static void sdk_render(int16_t *out, int n)
{
    if ((sdk_blocks++ & 3) == 0) {                /* the main loop's analog filter, as the port's control() */
        float cut = clampf(0.92f * (1.0f - 0.35f * cfg.env_to_af) + cfg.env_to_af * 0.45f * master_env, 0.0f, 1.0f);
        jt_filter((uint16_t)(cut * 1000.0f), 140);
    }
    render(out, n);
}
static void port_setup(void) { if (chat_style >= 0) zapbox_test_set(0, 1, chat_style); }

static const struct pt_ev KEYS[] = {
    { 0, 52, 120 }, { 9000, 52, 0 }, { 16000, 59, 100 }, { 20000, 59, 0 }, { 30000, 64, 127 }, { 50000, 64, 0 },
    { 64000, 45, 110 }, { 70000, 45, 0 },
};

int main(void)
{
    int fails = 0, e;
    /* the clipped engines' edges and the float phases' drift (the SDK's
     * sums of float increments) part them within a fraction of a second */
    pt_snr_len = PT_SEC / 5;
    for (e = 0; e < 6; e++) PT_CASE(fails, pt_one("zapbox", &xeng_zapbox, e, KEYS, 8, PT_SEC * 3, 20, 0));
    pt_snr_len = PT_SEC / 4;
    for (chat_style = 0; chat_style < 4; chat_style++)
        PT_CASE(fails, pt_one("zapchat", &xeng_zapbox, chat_style, 0, 0, PT_SEC * 3, 20, port_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
