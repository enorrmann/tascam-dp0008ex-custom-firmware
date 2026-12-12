/*
 * DSP effect module "reverb" (rev_core.h): mono in (the stereo send's
 * sum), stereo out.  Takes each sample's "Rev send".
 */
#include "rev_core.h"

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "reverb", (uint32_t)_image_end, (uint32_t)_bss_end, RV_NP, FXH_SEND_A, 1,
    {
        RV_PARAMS("Type", "Size", "Damp", "Width", "PreDly", "Level", "LPF", "Shimmer", "Gate", "Mod"),
    },
    init, set_param, process,
};

static int init(const struct fx_host *h) { return rv_init(h, fx_module.p); }
static void set_param(uint32_t id, int32_t v) { rv_set(id, v); }

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    while (n--) {
        rv_run((in[0] + in[1]) >> 1, &out[0], &out[1]);
        in += 2;
        out += 2;
    }
}
