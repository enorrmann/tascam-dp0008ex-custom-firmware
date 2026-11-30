/* Background copies of new samples into the project (see bgcopy.c). */
#ifndef BGCOPY_H
#define BGCOPY_H

#include <stddef.h>

#define BG_JOBS 16

void bg_init(void);                        /* before the main loop */
/* queue a copy src -> dst (rel = dst relative to the project); -1 = full */
int  bg_copy(const char *src, const char *dst, const char *rel);
int  bg_pending_src(const char *src, char *rel, size_t n);   /* 1 = src is on its way: rel */
int  bg_taken(const char *rel);            /* 1 = a copy is going to rel */
int  bg_busy(void);                        /* copies queued or running */
void bg_poll(void);                        /* UI loop: finished copies */
void bg_wait(void);                        /* UI: wait for all, with progress */

#endif
