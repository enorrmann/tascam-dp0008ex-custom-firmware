/*
 * DSP effect module "revdly": reverb (rev_core.h) and delay (dly_core.h)
 * at once, each with its own send: the link carries L = the mono sum x
 * each sample's "Rev send", R = the mono sum x "Dly send" (FXH_SEND_A |
 * FXH_SEND_B).  Route parallel: both outputs summed; serial: the delay's
 * output also feeds the reverb (echoes in the room).
 * 22.05 or 11.025 kHz only (min_div 2): the reverb takes ~34 / 17 KB, the
 * delay line the rest (~0.69 s / 1.7 s stereo).  The delay's "stereo" type
 * gets a mono input here (the link has no room for a stereo delay send).
 */
#include "rev_core.h"
#include "dly_core.h"

enum { P_ROUTE, P_RV0, P_DL0 = P_RV0 + RV_NP, NP = P_DL0 + DL_NP };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char routes[] = "parallel|serial";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "revdly", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_SEND_B | FXH_BLOCK, 2,
    {
        { "Route", 0, 1, 0, FXU_LIST, 0, routes },
        RV_PARAMS("R.Type", "R.Size", "R.Damp", "R.Width", "R.PreDly", "R.Level", "R.LPF",
                  "R.Shimr", "R.Gate", "R.Mod"),
        DL_PARAMS("D.Type", "D.Time", "D.Fback", "D.Damp", "D.Wow", "D.Level", "D.Pitch", "D.Bits",
                  "D.Decim", "D.Sync", "D.Scale", "D.Tilt", "D.Freeze", "D.Duck", "D.Chorus"),
    },
    init, set_param, process,
};

static int32_t serial;
static int32_t *dwk;                       /* host->work after the reverb's: the delay's block out */

static int init(const struct fx_host *h)
{
    serial = 0;
    dwk = h->work + 3 * FX_BLOCK;
    if (rv_init(h, fx_module.p + P_RV0)) return -1;     /* small lines: pool B first */
    return dl_init(h, fx_module.p + P_DL0);              /* the rest, one block */
}

static void set_param(uint32_t id, int32_t v)
{
    if (id == P_ROUTE) serial = v;
    else if (id < P_DL0) rv_set(id - P_RV0, v);
    else dl_set(id - P_DL0, v);
}

static void process(const int32_t *in, int32_t *out, uint32_t n)   /* by blocks: the delay, then the reverb */
{
    uint32_t k;
    for (k = 0; k < n; k++) {               /* the delay takes the R send (mono), the reverb the L */
        rv_x[k] = in[2 * k];
        dwk[2 * k] = dwk[2 * k + 1] = in[2 * k + 1];
    }
    dl_block(dwk, dwk, n);
    if (serial)
        for (k = 0; k < n; k++) rv_x[k] += (dwk[2 * k] + dwk[2 * k + 1]) >> 1;
    rv_block(out, n);
    for (k = 0; k < 2 * n; k++) out[k] += dwk[k];
}
