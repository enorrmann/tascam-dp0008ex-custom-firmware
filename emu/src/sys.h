/* SPDX-License-Identifier: MIT
 * emu: the MCF5249's peripherals as the DP-008EX uses them (README.md "Full system"): the interrupt controllers (SIM
 * and the secondary one), the timers, the UARTs, the DMA, the QSPI (LCD and LED register), the GPIO (keys, jog, power
 * key), the A/D converter (faders, knobs), the audio interface (IIS1/IIS2 out, IIS3 in, PDOR1/PDOR3/PDIR2) and the
 * flash media interface (sdcard.c). Time is the CPU's (cpu.t, tenths of a core cycle). */
#ifndef EMU_SYS_H
#define EMU_SYS_H
#include <stdint.h>
#include <stdio.h>

extern uint64_t sys_tps;                 /* tenths of a core cycle per second (140 MHz: 1.4e9) */
#define US(x) ((uint64_t)(x) * sys_tps / 1000000u)
#define MS(x) ((uint64_t)(x) * sys_tps / 1000u)

void sys_init(void);
extern uint64_t sys_next;                /* the next peripheral event (cpu.t) */
void sys_sync(void);                     /* bring the peripherals to cpu.t */
void sys_regs(FILE *f);                        /* dp8 EMU_REGS */
void sys_irq_present(void);              /* the pending interrupt level to the CPU, before a step */
void sys_irq_update(void);               /* a source changed */
void sys_schedule(uint64_t t);           /* an event at t */

/* the SIM's interrupt sources (IPR bits) */
enum { IRQ_SWT = 8, IRQ_T0, IRQ_T1, IRQ_I2C, IRQ_UART0, IRQ_UART1, IRQ_DMA0, IRQ_DMA1, IRQ_DMA2, IRQ_DMA3, IRQ_QSPI };

/* outputs */
typedef void (*audio_sink_fn)(int16_t l, int16_t r);
extern audio_sink_fn sys_audio_out;      /* IIS1 TX (the codec DAC), 44 100 frames a second */
typedef void (*audio_src_fn)(int16_t ol, int16_t or_, int16_t *l, int16_t *r);
extern audio_src_fn sys_audio_in;        /* IIS1 RX (the codec ADC): asked for a frame after each one out, which it is
                                          * given (a cable from the outputs to the inputs); 0: silence */
extern uint32_t sys_input_frames, sys_input_over;   /* frames into PDIR1; lost in it (nobody read in time) */
extern FILE *sys_uart_log;               /* UART0 text (klog) */
extern int sys_uart_echo;                /* also to stderr */
extern uint32_t sys_audio_under, sys_audio_frames, sys_send_frames, sys_mute;
extern uint16_t sys_leds;                /* the LED shift register (1 = lit) */
extern int sys_dsp_ack;                  /* answer the DSP's handshakes (the DSP itself is not emulated) */

/* inputs (the panel: dp8.c's script) */
int sys_key_code(const char *name);      /* the key's matrix index (row * 4 + col), -1 if unknown */
const char *sys_key_name(int code);
void sys_codec(const char *regs);         /* "51=30,52=0": the codec's registers go wrong (hex) */
void sys_key(int code, int down);
void sys_jog(int detents);               /* queued: a quadrature signal, 3 ms a state */
void sys_pot(int id, int v127);          /* fader / knob id (panel.c adcmap) to 0..127 */
void sys_power_key(int down);
void sys_foot(int down);

/* the LCD (ST7565, 132 x 65 RAM, 128 x 64 shown) */
extern uint8_t lcd_ram[9][132];
extern int lcd_on, lcd_adc_rev, lcd_inverse, lcd_allon, lcd_start, lcd_com_rev, lcd_writes;
void lcd_pixels(uint8_t px[64][128]);    /* what the panel shows, 1 = dark */
int lcd_png(const char *path, int scale);
void lcd_text(FILE *f);

/* raw access for sdcard.c (flash media registers MBAR2 + 0x460..0x47f) */
uint32_t fm_rd(uint32_t off, int size);
void fm_wr(uint32_t off, uint32_t v, int size);
void fm_sync(void);
#endif
