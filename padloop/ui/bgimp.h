/* PADLOOP: imports in the background (ui/bgimp.c), the drum machine's way (app/ui/bgcopy.c, OPTIMIZATIONS.md 6a): a
 * task below the UI converts a WAV into a new file of the project (wav_import: ".part", renamed when whole) while
 * the UI and the pads go on; the UI puts the file into its pad when it is done (imp_done). */
#ifndef BGIMP_H
#define BGIMP_H
#include <stdint.h>
#include "wav.h"

#define IMP_JOBS 8
typedef struct {
    char src[200], file[16], label[24];
    uint8_t proj, pad;
    const char *err;                      /* 0 ok */
    wav_res_t res;
} imp_job_t;

void imp_start(void);
int  imp_queue(const char *src, int proj, const char *file, int pad, const char *label);   /* 0 queued */
int  imp_busy(void);                      /* jobs queued or running */
int  imp_running(int *pad, uint32_t *pct);   /* 1: one converting now (its pad, how far) */
int  imp_done(imp_job_t *j);              /* (UI) a finished job: 1 */
int  imp_pending(const char *file);       /* a file a queued or running job will write (the save keeps it) */
void imp_wait(void (*progress)(uint32_t, uint32_t));   /* (UI) until every job is done (USB, save as) */

#endif
