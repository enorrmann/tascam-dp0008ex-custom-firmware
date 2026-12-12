/* SPORE port (eng/spore.c) against the SDK's float spore: each starter,
 * GROW, the arp on (a pattern of its own) */
#define main sdk_main
#include "../engines/sdk/examples/spore/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_spore;
void spore_test_set(int arp_pattern);
static int cur;

static void sdk_start(int preset)
{
    load_starter(preset, false);
    st.arp_pat = (uint8_t)(preset % ARP_PATS);
    sync_params();
    arp_on = 1;
    jt_filter(900, 80);
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void) { spore_test_set(cur % ARP_PATS); }

int main(void)
{
    int fails = 0;
    pt_snr_len = PT_SEC / 2;
    for (cur = 0; cur < 8; cur++) PT_CASE(fails, pt_one("spore", &xeng_spore, cur, 0, 0, PT_SEC * 3, 20, port_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
