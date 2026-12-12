/* SPEAK port (eng/speak.c): its speech engine against the SDK's float one */
#define main sdk_main
#include "../engines/sdk/examples/speak/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_speak;
void speak_test_say(int word, int note);

static const struct { const char *word; int note; int8_t set[7]; int speed, size; } CASE[] = {
    {"HELLO", 52, {0, 0, 0, 0, 0, 0, 0}, 50, 50}, {"SYNTHESIZER", 49, {0, 4, 0, 0, 3, 0, 0}, 50, 50},
    {"SEVEN", 55, {1, 8, 3, 0, 0, -5, 0}, 30, 70}, {"WATER", 47, {-1, 0, 0, 0, 0, 6, 5}, 70, 30},
};
static int cur;
static void sdk_start(int c)
{
    cur = c;
    for (int i = 0; i < SETTINGS; i++) setting[i] = CASE[c].set[i];
    E.speed = jt_exp2(1.0f - 2.0f * CASE[c].speed / 100.0f);
    E.ratio = jt_exp2((CASE[c].size / 100.0f - 0.5f) * 1.2f);
    say(find(CASE[c].word), CASE[c].note);
}
static void sdk_key(int note, int vel) { (void)note; (void)vel; }
static void sdk_render(int16_t *out, int n) { render(out, n); }
static void port_setup(void)
{
    int16_t *v = xeng_speak.vals;
    for (int i = 0; i < 7; i++) v[i] = CASE[cur].set[i];
    v[7] = (int16_t)CASE[cur].speed;
    v[8] = (int16_t)CASE[cur].size;
    xeng_speak.apply();
    speak_test_say(find(CASE[cur].word), CASE[cur].note);
}

int main(void)
{
    int fails = 0;
    for (int c = 0; c < 4; c++) {
        cur = c;
        PT_CASE(fails, pt_one("speak", &xeng_speak, c, 0, 0, PT_SEC * 2, 20, port_setup));
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
