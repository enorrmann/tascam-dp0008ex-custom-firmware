/* CHOIR port (eng/choir.c) against the SDK's float choir; the SDK's main loop
 * (its 8 ms control) is copied here without the panel */
#define main sdk_main
#include "../engines/sdk/examples/choir/main.c"
#undef main
#include "porttest.h"
extern const struct xeng xeng_choir;

static float pos_f, wander_f, wander_goal_f;
static uint16_t latched_f;
static uint8_t midi_f[VOICES], midi_latched_f[VOICES];
static int midi_nf, midi_latched_nf, blk;

static void sdk_start(int preset)
{
    choose(preset);
    pos_f = knob[WORD][0];
    aim(pos_f);
    for (int i = 0; i < JT_LPC_ORDER; i++) tract.k[i] = tract.k_goal[i];
    latched_f = JT_KEYBOARD_BIT(1) | JT_KEYBOARD_BIT(8) | JT_KEYBOARD_BIT(13);
    blk = 0;
}
static void sdk_key(int note, int vel)
{
    if (vel) {
        if (!midi_nf) { midi_latched_nf = 0; latched_f = 0; }
        if (midi_nf < VOICES) midi_f[midi_nf++] = (uint8_t)note;
        if (midi_latched_nf < VOICES) midi_latched_f[midi_latched_nf++] = (uint8_t)note;
    } else
        for (int i = 0; i < midi_nf; i++) if (midi_f[i] == note) { midi_f[i] = midi_f[--midi_nf]; break; }
}
static void sdk_control(void)
{
    float travel = knob[MOTION][1] - 0.5f, speed = 0.0f;
    if (travel > 0.06f || travel < -0.06f) {
        float a = (travel < 0 ? -travel : travel) - 0.06f;
        speed = (travel < 0 ? -1.0f : 1.0f) * 0.033f * jt_exp2(a * 13.5f);
    }
    pos_f += speed * 8.0f * 0.001f;
    if (pos_f > 1.0f) pos_f -= 1.0f;
    if (pos_f < 0.0f) pos_f += 1.0f;
    if (jt_rand() > 0.9f) wander_goal_f = jt_rand();
    wander_f += (wander_goal_f - wander_f) * 0.02f;
    float where = pos_f + wander_f * knob[MOTION][0] * 0.2f;
    where = where < 0.0f ? 0.0f : where > 1.0f ? 1.0f : where;
    aim(where);
    ratio = jt_exp2((knob[WORD][1] - 0.5f) * 1.2f);
    spread = knob[CHOIR][0];
    vibrato = knob[CHOIR][1];
    reverb_mix = knob[SPACE][0] * 1.3f;
    breath = knob[SPACE][1];
    attack = 0.002f / (0.003f + 1.2f * knob[SHAPE][0] * knob[SHAPE][0]);
    release = 0.002f / (0.01f + 2.5f * knob[SHAPE][1] * knob[SHAPE][1]);
    if (attack > 1.0f) attack = 1.0f;
    if (release > 1.0f) release = 1.0f;
    jt_filter((uint16_t)(knob[FILTER][0] * 1000.0f), (uint16_t)(knob[FILTER][1] * 1000.0f));
    uint8_t want[VOICES];
    int count = 0;
    for (int k = 0; k < 16 && count < VOICES; k++) if (latched_f & JT_KEYBOARD_BIT(k)) want[count++] = (uint8_t)(KEY_LOW + k);
    for (int i = 0; i < midi_latched_nf && count < VOICES; i++) want[count++] = midi_latched_f[i];
    sing(want, count);
}
static void sdk_render(int16_t *out, int n) { if ((blk++ & 3) == 0) sdk_control(); render(out, n); }

int main(void)
{
    static const struct pt_ev EV[] = { {48000, 57, 100}, {48000, 64, 100}, {56000, 57, 0}, {56000, 64, 0} };
    int fails = 0;
    static const int W[] = { 4, 0, 1, 5, 13, 20 };
    for (unsigned p = 0; p < sizeof W / sizeof W[0]; p++)
        PT_CASE(fails, pt_one("choir", &xeng_choir, W[p], EV, 4, PT_SEC * 3, 20, 0));
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
