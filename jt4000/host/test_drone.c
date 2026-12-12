/* DRONE port (eng/drone.c) against the SDK's float drone */
#define main sdk_main
#include "../engines/sdk/examples/drone/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_drone;
void drone_test_setup(void);
static int blk;

static void sdk_start(int preset)
{
    for (int i = 0; i <= SINE; i++) sine[i] = jt_sin((float)i * (1.0f / (float)SINE));
    jt_tape_init(&tape, tape_buf, TAPE);
    load(&scenes[preset]);
    morph = 1.0f;
    control(8);
    morph = 0.05f;
    blk = 0;
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { if ((blk++ & 3) == 0) control(8); render(out, n); }

int main(void)
{
    int fails = 0;
    for (int p = 0; p < 16; p++) PT_CASE(fails, pt_one("drone", &xeng_drone, p, 0, 0, PT_SEC * 3, 25, drone_test_setup));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
