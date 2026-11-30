/*
 * USB mode: the MCF5249 has no USB controller.  The DP-008EX has a USB
 * card-reader bridge wired to the same SD card; "USB mode" hands the card
 * bus over to it and the PC talks to the bridge.  Sequences copied from the
 * stock firmware:
 *
 *   USB ON  (FUN_0000d754, after FUN_0000d318 = flash media clock frozen):
 *           GPIO1 bit 6 = 1, wait ~0.1 s, GPIO1 bit 7 = 0
 *   USB OFF (FUN_0000d724, then the stock re-initialises everything):
 *           GPIO1 bit 7 = 1, short wait, GPIO1 bit 6 = 0
 *
 * Boot state is "off" (G1O = 0x02800080: bit 7 = 1, bit 6 = 0).
 * The card must not be touched by the kernel while the bridge owns it:
 * the file system is unmounted first and mounted again after USB off.
 */
#include "kernel.h"

#define USB_B6  (1UL << 6)
#define USB_B7  (1UL << 7)

static int on;

int usb_cable(void)
{
    return (GPIO_READ & USB_DET_BIT) != 0;     /* FUN_0000d704 */
}

int usb_active(void)
{
    return on;
}

void usb_on(void)
{
    fs_unmount();
    sd_release();                              /* clock frozen, card idle */
    gpio1_out_modify(0, USB_B6);
    delay_ms(120);
    gpio1_out_modify(USB_B7, 0);
    on = 1;
    klog("USB: tarjeta -> PC");
}

int usb_off(void)
{
    int r;
    gpio1_out_modify(0, USB_B7);
    delay_ms(2);
    gpio1_out_modify(USB_B6, 0);
    delay_ms(50);
    on = 0;
    klog("USB: tarjeta -> kernel");
    r = sd_init();
    if (r == 0)
        r = fs_mount();
    return r;
}
