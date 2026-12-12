/* STRUM port (eng/strum.c) against the SDK's float strum: auto-strum on,
 * each chord of the wheel with a model and a pattern of its own */
#define main sdk_main
#include "../engines/sdk/examples/strum/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_strum;
void strum_test_set(int model, int arp_pattern, int envf);
static int cur;

static void sdk_start(int preset)
{
    cfg.wheel_idx = (uint8_t)preset;
    cfg.pattern = (uint8_t)(cur % PATTERNS);
    cfg.env_follow = 0;
    apply_model_defaults(cur % MODELS);
    rebuild_strings();
    jt_filter(920, 40);
    arp_on = 1;
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { strum_test_set(cur % MODELS, cur % PATTERNS, 0); }

int main(void)
{
    int fails = 0;
    pt_snr_len = PT_SEC / 2;
    for (cur = 0; cur < 8; cur++) {
        pt_snr_len = cur % MODELS == MOD_EBOW ? PT_SEC / 10 : PT_SEC / 2;   /* the bow feeds noise back: it parts sooner */
        PT_CASE(fails, pt_one("strum", &xeng_strum, cur, 0, 0, PT_SEC * 3, 20, port_setup));
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
