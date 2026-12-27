/* PADLOOP: imports in the background (bgimp.h).  Priority 1, below the UI (2): it takes the CPU the UI and the
 * audio leave.  FatFs is reentrant (FF_FS_REENTRANT), the pool locked, each task's EMAC saved at a switch: the UI,
 * the disk task (streams, takes) and this one share the card.  wav_import's buffers are its own (wav.c). */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app.h"
#include "bgimp.h"

enum { J_FREE, J_QUEUED, J_RUN, J_DONE };
static struct { imp_job_t j; volatile uint8_t state; uint32_t seq; } jobs[IMP_JOBS];
static uint32_t seq;
static TaskHandle_t task_h;
static volatile uint32_t run_done, run_total;

static void progress(uint32_t d, uint32_t t) { run_done = d; run_total = t; }

static int next_job(void)
{
    int i, k = -1;
    for (i = 0; i < IMP_JOBS; i++)
        if (jobs[i].state == J_QUEUED && (k < 0 || jobs[i].seq < jobs[k].seq)) k = i;
    return k;
}

static void task(void *arg)
{
    (void)arg;
    for (;;) {
        char dst[48];
        int k = next_job();
        imp_job_t *j;
        if (k < 0) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        j = &jobs[k].j;
        jobs[k].state = J_RUN;
        run_done = 0;
        run_total = 1;
        proj_path(dst, sizeof dst, j->proj, j->file);
        j->err = wav_import(j->src, dst, &j->res, progress);
        __asm volatile("" ::: "memory");
        jobs[k].state = J_DONE;
    }
}

void imp_start(void)
{
    if (!task_h) xTaskCreate(task, "import", 1024, NULL, 1, &task_h);
}

int imp_queue(const char *src, int proj, const char *file, int pad, const char *label)
{
    int i;
    for (i = 0; i < IMP_JOBS; i++)
        if (jobs[i].state == J_FREE) {
            imp_job_t *j = &jobs[i].j;
            memset(j, 0, sizeof *j);
            strncpy(j->src, src, sizeof j->src - 1);
            strncpy(j->file, file, sizeof j->file - 1);
            strncpy(j->label, label, sizeof j->label - 1);
            j->proj = (uint8_t)proj;
            j->pad = (uint8_t)pad;
            jobs[i].seq = ++seq;
            __asm volatile("" ::: "memory");
            jobs[i].state = J_QUEUED;
            xTaskNotifyGive(task_h);
            return 0;
        }
    return -1;
}

int imp_busy(void)
{
    int i;
    for (i = 0; i < IMP_JOBS; i++)
        if (jobs[i].state == J_QUEUED || jobs[i].state == J_RUN) return 1;
    return 0;
}

int imp_running(int *pad, uint32_t *pct)
{
    int i;
    for (i = 0; i < IMP_JOBS; i++)
        if (jobs[i].state == J_RUN) {
            uint32_t t = run_total ? run_total : 1u;
            *pad = jobs[i].j.pad;
            *pct = run_done >= t ? 100u : run_done / (t / 100u + 1u);
            return 1;
        }
    return 0;
}

int imp_done(imp_job_t *out)
{
    int i;
    for (i = 0; i < IMP_JOBS; i++)
        if (jobs[i].state == J_DONE) {
            *out = jobs[i].j;
            jobs[i].state = J_FREE;
            return 1;
        }
    return 0;
}

int imp_pending(const char *file)
{
    int i;
    for (i = 0; i < IMP_JOBS; i++)
        if ((jobs[i].state == J_QUEUED || jobs[i].state == J_RUN || jobs[i].state == J_DONE) &&
            !strcmp(jobs[i].j.file, file))
            return 1;
    return 0;
}

void imp_wait(void (*prog)(uint32_t, uint32_t))
{
    while (imp_busy()) {
        if (prog) prog(run_done, run_total ? run_total : 1u);
        delay_ms(50);
    }
}
