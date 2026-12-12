/* the ported engines' shared bits (see xport.h) */
#include "xport.h"

const char *const X_ONOFF[2] = { "off", "on" };
const char *const XENG_ACTION[1] = { "press REC" };
const char *const XENG_LSAVE[1] = { "press REC" };
const char *const XENG_LLOAD[1] = { "press REC" };
const char *const X_PLAY[2] = { "stop", "play" };
const char *const X_NUM[32] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16",
    "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32",
};

#if XUI
#include "kernel.h"

void xp_wave(int x0, int y0, int w, int h, const int32_t *v, int n)
{
    int x, last = -1;
    for (x = 0; x < w; x++) {
        int32_t s = v[x * n / w];
        int y = y0 + h / 2 - (int)((s >> 8) * (h / 2) >> 16), a, b;
        if (y < y0) y = y0;
        if (y >= y0 + h) y = y0 + h - 1;
        if (last < 0) last = y;
        a = last < y ? last : y;
        b = last < y ? y : last;
        gfx_fill(x0 + x, a, 1, b - a + 1, 1);
        last = y;
    }
}

void xp_bar(int x, int y, int w, int h, int32_t v)
{
    int f = (int)(((v < 0 ? 0 : v > X1 ? X1 : v) >> 8) * (w - 2) >> 16);
    gfx_rect(x, y, w, h);
    gfx_fill(x + 1, y + 1, f, h - 2, 1);
}
#endif
