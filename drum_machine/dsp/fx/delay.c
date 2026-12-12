/*
 * DSP effect module "delay" (dly_core.h): the longest time depends on the
 * rate: ~0.4 s at 44.1 kHz, ~0.8 s at 22.05, ~1.6 s at 11.025 (stereo
 * line).  Takes each sample's "Dly send".
 */
#include "dly_core.h"

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "delay", (uint32_t)_image_end, (uint32_t)_bss_end, DL_NP, FXH_SEND_B, 1,
    {
        DL_PARAMS("Type", "Time", "Fback", "Damp", "Wow", "Level", "Pitch", "Bits", "Decim",
                  "Sync", "Scale", "Tilt", "Freeze", "Duck", "Chorus"),
    },
    init, set_param, process,
};

static int init(const struct fx_host *h) { return dl_init(h, fx_module.p); }
static void set_param(uint32_t id, int32_t v) { dl_set(id, v); }

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    while (n--) {
        dl_run(in[0], in[1], &out[0], &out[1]);
        in += 2;
        out += 2;
    }
}
