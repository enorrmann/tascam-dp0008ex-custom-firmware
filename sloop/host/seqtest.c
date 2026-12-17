/* SPDX-License-Identifier: GPL-3.0-only
 * The sequencer on the PC: steps entered through the API (parts 1-3 and the drum track, a lock on part 1), the
 * project taken (sl_project_get) to a file and put back, the transport played, the render hashed. In a second
 * process the project loaded from that file must play the same render, word for word.
 *   ./seqtest save F; ./seqtest load F    each prints the render's hash and peak (make seqcheck compares them)
 * Checks the sequencer's data (core.h trk_sq: in the SDRAM on the unit) after a change to where it lives. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../port/sloop.c"

static uint32_t run(uint32_t blocks, int32_t *peak)
{
    uint32_t h = 2166136261u, b, i;
    int32_t lr[2 * CTL], send[2 * CTL];
    for (b = 0; b < blocks; b++) {
        sl_render(lr, send, 0, CTL);
        sl_post(lr, CTL);
        for (i = 0; i < 2 * CTL; i++) {
            h = (h ^ (uint32_t)lr[i]) * 16777619u;
            if (lr[i] > *peak) *peak = lr[i];
        }
    }
    return h;
}

int main(int argc, char **argv)
{
    static uint8_t buf[1 << 20];
    uint32_t n, h, s;
    int32_t pk = 0;
    FILE *f;
    int load = argc > 2 && !strcmp(argv[1], "load");
    if (argc < 3) { fprintf(stderr, "seqtest save|load FILE\n"); return 2; }
    sl_init();
    n = sl_project_size();
    if (n > sizeof buf) { printf("project %u B > buffer\n", n); return 1; }
    if (load) {
        f = fopen(argv[2], "rb");
        if (!f || fread(buf, 1, n, f) != n) { printf("no project in %s\n", argv[2]); return 1; }
        fclose(f);
        if (sl_project_put(buf, n)) { printf("project put refused\n"); return 1; }
    } else {
        for (s = 0; s < 16; s += 2) {
            sl_step_add(0, (int)s, 48 + (int)(s % 5));
            if (s % 4 == 0) sl_step_add(1, (int)s, 60 + (int)s);
            if (s % 8 == 2) sl_step_add(2, (int)s, 67);
        }
        for (s = 0; s < 16; s++) {
            if (s % 4 == 0) sl_dstep_toggle((int)s, 0);
            if (s % 8 == 4) sl_dstep_toggle((int)s, 1);
            if (s % 2 == 1) sl_dstep_toggle((int)s, 2);
        }
        /* a lock: part 1's step 4 sets its first sound parameter (seq.c: TSQ(t)->lock) */
        trk_sq[0].lock[0].step = 4, trk_sq[0].lock[0].param = P_E0, trk_sq[0].lock[0].val = 100;
        sl_project_get(buf);
        f = fopen(argv[2], "wb");
        if (!f || fwrite(buf, 1, n, f) != n) { printf("cannot write %s\n", argv[2]); return 1; }
        fclose(f);
        sl_project_put(buf, n);                          /* (as the load: the same state from here) */
    }
    sl_play();
    h = run(2000, &pk);
    printf("%08x peak %d\n", h, pk);
    return pk < 1000;
}
