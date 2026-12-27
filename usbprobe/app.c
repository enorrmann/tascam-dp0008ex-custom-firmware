/* SPDX-License-Identifier: MIT
 * usbprobe: what the DP-008EX's USB card-reader chip does with the SD card (README.md).
 *
 * The MCF5249 reads every pin in GPIO_READ / GPIO1_READ whatever the pin's function (UM 9.8.1). The SD pins are
 * made inputs (high impedance, so the CPU never drives the bus the chip uses), the stock USB ON sequence is run
 * (GPIO1 bit 6 = 1, 120 ms, bit 7 = 0) and, with interrupts off, a tight loop samples the clock and, at each rising
 * edge, the command and data lines, into SDRAM. Then the card is taken back (the stock USB OFF), mounted, and the
 * capture and its decoding (sddec.c) are written to /USBPROBE.
 *
 *   SCLKOUT  GPIO15  GPIO_READ bit 15     CMD  GPIO34  GPIO1_READ bit 2
 *   SDATA0   GPIO54  GPIO1_READ bit 22    D1   GPIO9   GPIO_READ bit 9
 *   SDATA3   GPIO56  GPIO1_READ bit 24    D2   RSTO/SDATA2 (no GPIO: not read)
 */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "kernel.h"
#include "sys.h"
#include "kfile.h"
#include "mempool.h"
#include "sddec.h"
#include "bench.h"
#include "rtbench.h"

const char app_name[] = "USBPROBE 1.0";

#define P_CLK  (1u << 15)        /* GPIO_READ */
#define P_D1   (1u << 9)
#define P1_CMD (1u << 2)         /* GPIO1_READ */
#define P1_D0  (1u << 22)
#define P1_D3  (1u << 24)
#define USB_B6 (1u << 6)         /* GPIO1_OUT, usb.c */
#define USB_B7 (1u << 7)

#define T_B6_MS   100u           /* capture start -> bit 6 = 1 */
#define T_B7_MS   220u           /* -> bit 7 = 0 (the stock waits ~0.1 s; usb.c 120 ms) */
#define T_END_MS  (T_B7_MS + 6000u)
#define CAP_MAX   (4u << 20)     /* bytes of records at most */
#define TPMS      (PROF_HZ / 1000u)

static cap_hdr_t H;
static uint16_t *rec;
static uint32_t rec_max;

/* the SD lines of one edge, packed (sddec.h CAP_*) */
static inline uint32_t pack(uint32_t g, uint32_t g1)
{
    return ((g1 >> 2) & 1u) | ((g1 >> 21) & 0xAu) | ((g >> 7) & 4u);
}

static void snap(int i)
{
    H.snap[i][0] = GPIO_READ;
    H.snap[i][1] = GPIO1_READ;
}

/* interrupts off for the whole run (~6.3 s): every gap would lose clock edges */
static void __attribute__((noinline)) capture(void)
{
    uint16_t *b = rec;
    const uint32_t max = rec_max - 4u;
    uint32_t n = 0, it = 0, last = 0, edges = 0, ticks = 0, step = 0;
    uint32_t prev = GPIO_READ, g0 = prev, g10 = GPIO1_READ, acc = 0, acc1 = 0;
    uint16_t t0 = TCN0;

    for (;;) {
        uint32_t k;
        for (k = 512; k; k--) {
            uint32_t g = GPIO_READ;
            it++;
            if ((g ^ prev) & P_CLK) {
                prev = g;
                if (g & P_CLK) {
                    uint32_t g1 = GPIO1_READ, d = it - last;
                    edges++;
                    acc1 |= g1 ^ g10;
                    if (n < max) {
                        if (d > CAP_DMAX) {
                            b[n++] = (uint16_t)(CAP_GAP | d);
                            d = 0;
                        }
                        b[n++] = (uint16_t)(d << 4 | pack(g, g1));
                        last = it;
                    }
                }
            }
        }
        {
            uint16_t t = TCN0;
            ticks += (uint16_t)(t - t0);
            t0 = t;
        }
        acc |= GPIO_READ ^ g0;
        acc1 |= GPIO1_READ ^ g10;
        if (it - last > 0x7000u && n < max) {           /* keeps every record's count in its bits */
            b[n++] = (uint16_t)(CAP_GAP | (it - last));
            last = it;
        }
        if (step < 2 && ticks >= (step ? T_B7_MS : T_B6_MS) * TPMS) {
            if (it != last)
                b[n++] = (uint16_t)(CAP_GAP | (it - last));
            last = it;
            if (!step) {
                snap(0);
                gpio1_out_modify(0, USB_B6);
                snap(1);
            } else {
                snap(2);
                gpio1_out_modify(USB_B7, 0);
                snap(3);
            }
            b[n++] = CAP_GAP;                           /* the marker */
            step++;
        }
        if (step == 2 && (ticks >= T_END_MS * TPMS || n >= max))
            break;
    }
    snap(4);
    H.magic = CAP_MAGIC;
    H.n = n;
    H.edges = edges;
    H.iters = it;
    H.ticks = ticks;
    H.moved[0] = acc;
    H.moved[1] = acc1;
}

/* ---- the text log ---- */
static char *lg;
static uint32_t lgn, lgmax;

static void lput(const char *s)
{
    uint32_t l = strlen(s);
    if (lgn + l + 2 > lgmax)
        return;
    memcpy(lg + lgn, s, l);
    lgn += l;
    lg[lgn++] = '\r';
    lg[lgn++] = '\n';
}
static void lprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lprintf(const char *fmt, ...)
{
    char s[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    lput(s);
}
static void dec_out(void *ctx, const char *s) { (void)ctx; lput(s); }

static const char *SNAPN[CAP_NSNAP] = {"start", "bit 6 = 1", "before bit 7 = 0", "after bit 7 = 0", "end", "remounted"};

static void lines_of(char *s, int n, uint32_t g, uint32_t g1)
{
    snprintf(s, n, "CLK %u CMD %u D0 %u D1 %u D3 %u  USB_DET %u", !!(g & P_CLK), !!(g1 & P1_CMD), !!(g1 & P1_D0),
             !!(g & P_D1), !!(g1 & P1_D3), !!(g & USB_DET_BIT));
}

static void screen(const char *l1, const char *l2, const char *l3, const char *l4)
{
    gfx_clear();
    gfx_text(0, 0, app_name);
    gfx_line_inv(0);
    if (l1) gfx_text(0, 14, l1);
    if (l2) gfx_text(0, 26, l2);
    if (l3) gfx_text(0, 38, l3);
    if (l4) gfx_text(0, 50, l4);
    lcd_flush();
}

static int run(int idx, char *res, int resn)
{
    uint32_t t_wr;
    uint32_t sv_f, sv_e, sv_f1, sv_e1, sr, good, cable = usb_cable(), i;
    const uint32_t m0 = P_CLK | P_D1, m1 = P1_CMD | P1_D0 | P1_D3;
    char path[40], s[80];
    int r;

    screen("Capturando 6 s...", "no toques nada", cable ? "cable USB: SI" : "cable USB: NO (sin PC?)", NULL);
    memset(&H, 0, sizeof H);
    fs_unmount();
    sd_release();                                       /* as usb_on: clock frozen, card idle */
    gpio_out_modify(0, AUDIO_MUTE_BIT);
    sr = irq_disable();
    sv_f = GPIO_FUNCTION, sv_e = GPIO_ENABLE, sv_f1 = GPIO1_FUNCTION, sv_e1 = GPIO1_ENABLE;
    GPIO_ENABLE = sv_e & ~m0;                           /* inputs first, then GPIO function: never driven */
    GPIO1_ENABLE = sv_e1 & ~m1;
    GPIO_FUNCTION = sv_f | m0;
    GPIO1_FUNCTION = sv_f1 | m1;
    capture();
    gpio1_out_modify(0, USB_B7);                        /* the stock USB OFF (usb.c) */
    delay_loops(20000);
    gpio1_out_modify(USB_B6, 0);
    GPIO_FUNCTION = sv_f;
    GPIO1_FUNCTION = sv_f1;
    GPIO_ENABLE = sv_e;
    GPIO1_ENABLE = sv_e1;
    irq_restore(sr);
    delay_ms(50);
    r = sd_init();
    if (r == 0)
        r = fs_mount();
    snap(5);
    t_wr = 0;
    gpio_out_modify(AUDIO_MUTE_BIT, 0);
    if (r) {
        snprintf(res, resn, "SD no monta (%d)", r);
        return -1;
    }

    lgn = 0;
    lprintf("usbprobe capture %d (%s)", idx, app_name);
    lprintf("cable USB (GPIO_READ bit 12): %s", cable ? "connected" : "NOT connected");
    lprintf("pins before: GPIO_FUNCTION %08x GPIO_ENABLE %08x GPIO_OUT %08x", (unsigned)sv_f, (unsigned)sv_e,
            (unsigned)GPIO_OUT);
    lprintf("             GPIO1_FUNCTION %08x GPIO1_ENABLE %08x GPIO1_OUT %08x PLLCR %08x", (unsigned)sv_f1,
            (unsigned)sv_e1, (unsigned)GPIO1_OUT, (unsigned)PLLCR);
    for (i = 0; i < CAP_NSNAP; i++) {
        lines_of(s, sizeof s, H.snap[i][0], H.snap[i][1]);
        lprintf("lines %-17s GPIO_READ %08x GPIO1_READ %08x  %s", SNAPN[i], (unsigned)H.snap[i][0],
                (unsigned)H.snap[i][1], s);
    }
    lprintf("bits that moved during the capture: GPIO_READ %08x GPIO1_READ %08x (SD: CLK %s CMD %s D0 %s D1 %s D3 %s)",
            (unsigned)H.moved[0], (unsigned)H.moved[1], H.moved[0] & P_CLK ? "yes" : "no",
            H.moved[1] & P1_CMD ? "yes" : "no", H.moved[1] & P1_D0 ? "yes" : "no", H.moved[0] & P_D1 ? "yes" : "no",
            H.moved[1] & P1_D3 ? "yes" : "no");
    lput("");
    good = sddec_run(&H, rec, dec_out, 0);
    lput("");
    lput("CAPn.BIN: this header (sddec.h cap_hdr_t, big endian) then the 16-bit records; usbprobe/host/sddump "
         "decodes it on the PC (every frame)");

    kf_mkdirs("/USBPROBE/X");
    snprintf(path, sizeof path, "/USBPROBE/CAP%d.BIN", idx);
    {
        /* header + records in one buffer (kf_write writes one block) */
        uint8_t *w = (uint8_t *)rec - sizeof H;
        memcpy(w, &H, sizeof H);
        uint32_t u0 = cpu_us();
        r = kf_write(path, w, sizeof H + H.n * 2u);
        t_wr = cpu_us() - u0;
    }
    lprintf("CAP%d.BIN: %u bytes written in %u ms", idx, (unsigned)(sizeof H + H.n * 2u), (unsigned)(t_wr / 1000u));
    snprintf(path, sizeof path, "/USBPROBE/PROBE%d.LOG", idx);
    if (kf_write(path, lg, lgn) < 0 || r < 0) {
        snprintf(res, resn, "error al escribir");
        return -1;
    }
    snprintf(path, sizeof path, "/USBPROBE/KLOG%d.TXT", idx);
    fs_log_append(path);
    snprintf(res, resn, "%u flancos %u tramas", (unsigned)H.edges, (unsigned)good);
    klog("usbprobe: capture %d, %u records, %u edges, %u good frames", idx, (unsigned)H.n, (unsigned)H.edges,
         (unsigned)good);
    return 0;
}

static void cal_out(const char *s) { lput(s); }

/* the emulator's calibration (bench.c) into /USBPROBE/EMUCAL.TXT, once a boot */
static void calibrate(uint32_t boot_ms, char *res, int resn)
{
    screen("Calibrando...", "(pruebas para el", "emulador, ~3 s)", NULL);
    lgn = 0;
    bench_run(rec, boot_ms, cal_out);
    kf_mkdirs("/USBPROBE/X");
    if (sys_storage_ok() && kf_write("/USBPROBE/EMUCAL.TXT", lg, lgn) >= 0)
        snprintf(res, resn, "EMUCAL ok");
    else
        snprintf(res, resn, "EMUCAL no");
    klog("usbprobe: calibration, %u bytes", (unsigned)lgn);
}

/* the kernel's own costs (rtbench.c) into /RTBENCH.TXT, the card's root, once a boot */
static void kernel_costs(char *res, int resn)
{
    uint32_t n = strlen(res);
    screen("Midiendo el kernel", "(interrupciones, tareas,", "~7 s; el audio se corta)", NULL);
    lgn = 0;
    rtbench_run(cal_out);
    if (sys_storage_ok() && kf_write("/RTBENCH.TXT", lg, lgn) >= 0)
        snprintf(res + n, resn - n, ", RTBENCH ok");
    else
        snprintf(res + n, resn - n, ", RTBENCH no");
    klog("usbprobe: kernel costs, %u bytes", (unsigned)lgn);
}

void app_main(void)
{
    uint32_t boot_ms = uptime_ms();
    struct panel_event e;
    char res[40] = "", st[40];
    int idx = 1;
    uint8_t *mem;

    rec_max = pool_largest();
    if (rec_max > CAP_MAX + 64u)
        rec_max = CAP_MAX + 64u;
    mem = pool_alloc(rec_max);
    lgmax = 64u << 10;
    lg = pool_alloc(lgmax);
    if (!mem || !lg) {
        screen("sin memoria", NULL, NULL, NULL);
        for (;;)
            sys_get_event(&e, 1000);
    }
    rec = (uint16_t *)(mem + 64);                       /* room for the header before the records */
    rec_max = (rec_max - 64u) / 2u;
    while (sys_storage_ok()) {                          /* next free number */
        char p[32];
        snprintf(p, sizeof p, "/USBPROBE/PROBE%d.LOG", idx);
        if (kf_exists(p) != 1)
            break;
        idx++;
    }
    calibrate(boot_ms, res, sizeof res);
    kernel_costs(res, sizeof res);
    for (;;) {
        snprintf(st, sizeof st, "cable USB: %s", usb_cable() ? "SI" : "NO");
        screen("1 conecta USB al PC", "2 PLAY: capturar", st, res[0] ? res : "MENU: sistema");
        if (!sys_get_event(&e, 300) || e.type != EV_PRESS)
            continue;
        if (e.code == K_MENU)
            sys_menu();
        else if (e.code == K_PLAY) {
            char r2[40];
            if (run(idx, r2, sizeof r2) == 0) {
                snprintf(res, sizeof res, "%d: %s", idx, r2);
                idx++;
            } else
                snprintf(res, sizeof res, "%s", r2);
        }
    }
}
