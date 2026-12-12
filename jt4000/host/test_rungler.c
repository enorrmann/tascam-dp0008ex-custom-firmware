/* RUNGLER port (eng/rungler.c) against the SDK's float rungler: each of
 * the 8 presets as it starts (chaos: the two part soon, the window is short) */
#define main sdk_main
#include "../engines/sdk/examples/rungler/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_rungler;

static void sdk_start(int preset)
{
    clear_floats(disp_s, DISP_STAGES);
    jt_tape_init(&delay_tape, delay_buf, DELAY_LEN);
    load_preset(preset);
    jt_filter(880, 280);
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { render(out, n); }

int main(void)
{
    int fails = 0;
    pt_snr_len = 300;                       /* chaos: one bit clocked otherwise and the two part */
    for (int p = 0; p < 8; p++) PT_CASE(fails, pt_one("rungler", &xeng_rungler, p, 0, 0, PT_SEC * 3, 30, 0));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
