/*
 * The stream service task (app/core/sstream.c): reads the card for every
 * streamed voice, the emptiest ring first.  Above the UI and the copies,
 * below audio (6).  While a slot runs it looks again every 2 ms: a ring of
 * 8192 frames read in 4096-frame pieces leaves ~90 ms of slack at 44.1 kHz.
 * (k2.1) None running, it sleeps until the engine's request kicks it (no
 * 500 wake-ups a second at rest: OPTIMIZATIONS.md section 0).
 */
#include "app.h"
#include "sstream.h"
#include "FreeRTOS.h"
#include "task.h"

static TaskHandle_t strm_h;
static void strm_kick(void) { if (strm_h) xTaskNotifyGive(strm_h); }

static void strm_task(void *arg)
{
    (void)arg;
    for (;;) {
        while (sstream_service())
            ;
        ulTaskNotifyTake(pdTRUE, sstream_active() ? 2 : portMAX_DELAY);
    }
}

void strm_task_start(void)
{
    sstream_set_task(1);
    xTaskCreate(strm_task, "sstream", 1024, NULL, 5, &strm_h);
    sstream_kick = strm_kick;
}
