/*
 * Background copies of new samples into the project.
 *
 * Assigning a sample loads it from where it is (fast) and gives the kit its
 * final name in the project's SAMPLES folder at once; this low-priority
 * task (below the UI) copies the file there afterwards ("name.part", then
 * renamed).  FatFs is reentrant (FF_FS_REENTRANT), so the UI keeps working
 * on the card meanwhile.  Before anything that needs the files complete
 * (USB mode, power off, project operations) the UI calls bg_wait().
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "bgcopy.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

enum { J_FREE, J_QUEUED, J_RUN, J_DONE, J_FAIL };

static struct job {
    char src[DM_PATH_MAX], dst[DM_PATH_MAX], rel[DM_PATH_MAX];
    volatile uint8_t state;
    uint32_t seq, size;
    volatile uint32_t done;
    uint8_t conv;                        /* converted (rate / bits / channels), not copied */
} jobs[BG_JOBS];
static uint32_t seq;
static SemaphoreHandle_t wake;

static struct job *next_job(void)
{
    struct job *j = 0;
    int i;
    for (i = 0; i < BG_JOBS; i++)
        if (jobs[i].state == J_QUEUED && (!j || jobs[i].seq < j->seq)) j = &jobs[i];
    return j;
}

static void bg_task(void *arg)
{
    (void)arg;
    for (;;) {
        struct job *j = next_job();
        if (!j) {
            xSemaphoreTake(wake, portMAX_DELAY);
            continue;
        }
        j->state = J_RUN;
        dm_conv_ms = 0;
        j->conv = (uint8_t)dm_import_needed(j->src, 0);
        j->state = dm_import_into(j->src, j->dst, 0, &j->done) ? J_FAIL : J_DONE;
        klog("import %.12s %s %u io%u", strrchr(j->rel, '/') ? strrchr(j->rel, '/') + 1 : j->rel,
             j->state == J_DONE ? "ok" : "ERR", (unsigned)dm_conv_ms, (unsigned)dm_conv_io_ms);
    }
}

void bg_init(void)
{
    wake = xSemaphoreCreateBinary();
    xTaskCreate(bg_task, "bgcopy", 1024, NULL, 1, NULL);   /* below the UI (2) */
}

int bg_copy(const char *src, const char *dst, const char *rel)
{
    int i;
    uint32_t sz = 0, st;
    for (i = 0; i < BG_JOBS; i++)
        if (jobs[i].state == J_FREE) break;
    if (i == BG_JOBS) return -1;
    dm_stat(src, &sz, &st);
    dm_strlcpy(jobs[i].src, src, sizeof jobs[i].src);
    dm_strlcpy(jobs[i].dst, dst, sizeof jobs[i].dst);
    dm_strlcpy(jobs[i].rel, rel, sizeof jobs[i].rel);
    jobs[i].seq = ++seq;
    jobs[i].size = sz;
    jobs[i].done = 0;
    jobs[i].state = J_QUEUED;
    xSemaphoreGive(wake);
    return 0;
}

static int active(const struct job *j) { return j->state == J_QUEUED || j->state == J_RUN; }

int bg_pending_src(const char *src, char *rel, size_t n)
{
    int i;
    for (i = 0; i < BG_JOBS; i++)
        if (active(&jobs[i]) && !strcmp(jobs[i].src, src)) {
            dm_strlcpy(rel, jobs[i].rel, n);
            return 1;
        }
    return 0;
}

int bg_taken(const char *rel)
{
    int i;
    for (i = 0; i < BG_JOBS; i++)
        if (active(&jobs[i]) && !strcmp(jobs[i].rel, rel)) return 1;
    return 0;
}

int bg_busy(void)
{
    int i, n = 0;
    for (i = 0; i < BG_JOBS; i++) n += active(&jobs[i]);
    return n;
}

/* finished copies: the loaded sample now goes by its project path; a
 * failure is reported (the kit names a file that is not there) */
void bg_poll(void)
{
    int i;
    for (i = 0; i < BG_JOBS; i++) {
        struct job *j = &jobs[i];
        if (j->state == J_DONE) {
            smp_rename(j->src, j->dst);
            klog("copied %.30s", j->rel);
            if (j->conv) app_sample_converted(j->dst);
            j->state = J_FREE;
        } else if (j->state == J_FAIL) {
            klog("copy FAILED %.26s", j->rel);
            j->state = J_FREE;
            ui_message("Copy failed", j->rel, "assign it again");
            A.dirty = 1;
        }
    }
}

/* UI: wait until every copy is done, with progress on screen */
void bg_wait(void)
{
    uint32_t t0 = uptime_ms();
    while (bg_busy()) {
        int i, left = bg_busy();
        struct job *j = 0;
        for (i = 0; i < BG_JOBS; i++)
            if (jobs[i].state == J_RUN) j = &jobs[i];
        if (uptime_ms() - t0 > 150) {                    /* short waits: no flicker */
            char what[32];
            const char *nm = j ? strrchr(j->rel, '/') : 0;
            snprintf(what, sizeof what, "%d left: %.18s", left, nm ? nm + 1 : "");
            ui_progress("Copying samples", what, j ? j->done : 0, j && j->size ? j->size : 1);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    bg_poll();
}
