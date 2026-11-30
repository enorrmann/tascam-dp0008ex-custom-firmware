/*
 * WAV reader: RIFF/WAVE with PCM 8/16/24/32-bit, IEEE float 32-bit,
 * WAVE_FORMAT_EXTENSIBLE, any sample rate, any channel count (the first
 * two channels are kept), "smpl" loop points, "clm " wavetable frame size.  Converts to int16.
 */
#ifndef WAV_H
#define WAV_H

#include <stdint.h>
#include "dmio.h"

struct wav_info {
    uint16_t channels;
    uint16_t bits;
    uint16_t is_float;
    uint16_t block;              /* bytes per frame in the file */
    uint32_t rate;
    uint32_t data_off, data_len;
    uint32_t frames;
    int      has_loop;
    uint32_t loop_start, loop_end;
    uint32_t clm;                /* wavetable frame size from a "clm " chunk
                                  * ("<!>2048 ...", Serum format), 0 = none */
};

/* 0 = ok, < 0 = not a supported WAV (see wav_error) */
int wav_read_info(dmfile *f, struct wav_info *wi);
const char *wav_error(int err);

/* Convert n frames from file bytes to int16 with out_ch (1 or 2) channels. */
void wav_convert(const uint8_t *src, uint32_t n, const struct wav_info *wi, int16_t *dst, int out_ch);

#endif
