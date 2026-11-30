/* Effects DSP start-up (see dsp.c). */
#ifndef DSP_H
#define DSP_H
#include <stdint.h>
struct dsp_state {
    int started, err;
    uint8_t ack[3], ok[3], cmd[3];
    uint32_t ms, int_en, int_stat0;
    uint8_t rx[96];
    uint32_t rx_n;
    int osc;
    uint8_t byp[2];
    uint32_t beats;
};
extern struct dsp_state dsp;
int dsp_start(void);
int dsp_start_own(void);        /* own pass-through program (dsp/dsp_own.S) */
uint32_t dsp_heartbeats(void);
void dsp_poll_rx(void);
int  dsp_send_raw(const uint8_t *d, uint32_t n);
void scr_dspprobe(void);        /* dspprobe.c, system menu */
int  dsp_osc(int on);           /* DSP 440 Hz oscillator on the effect return */
void dsp_log_rx(const char *what);
int dsp_command(const uint8_t *d, uint32_t n);   /* 0 ok, 1 no answer, <0 error */           /* 0 = the DSP answered every step */
#endif
