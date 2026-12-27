/* Drum machine application (device side): shared state of the screens. */
#ifndef APP_H
#define APP_H

#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "dm.h"
#include "engine.h"
#include "files.h"
#include "smplib.h"
#include "tracker.h"

#define APP_VERSION "2.0.0"
#define AUDIO_RATE  44100
#define UI_DRAW_MS  40                     /* shortest time between two redraws */
#define UI_LIVE_MS  120                    /* (k2.1) a value that moves by itself (the step playing): its rate */
extern volatile uint32_t app_events, app_draws;   /* CPU log: panel events, redraws */
extern volatile uint8_t app_where;
extern volatile uint32_t app_draw_us, app_ctl_us, app_save_us;   /* CPU log: time spent */                /* CPU log: 0 home, 1 tracker, 2 sample settings */

enum { SCR_HOME, SCR_TRACK, SCR_COUNT };

struct app {
    struct project proj;
    struct kit     kit;
    int  sel;                    /* selected kit sample 0..size-1 */
    int  bank;                   /* pads play samples bank*8 .. bank*8+7 */
    int  screen;
    int  kit_dirty;
    int  dirty;                  /* redraw */
    uint32_t storage_gen;
};
extern struct app A;

/* app.c */
void app_redraw(void);
void mixspan_select(void);                 /* (kernel src/mixspan_sel.c) CHECK=1 builds: the EMAC voice loops checked */
int  app_common_event(const struct panel_event *e);   /* 1 = consumed */
void app_kit_path(char *dst, size_t n, const char *kitname);
void app_set_slot(int i, const char *src);   /* kit sample i: "" clears, else copies src into the project and uses it */
void app_sample_path(char *dst, size_t n, const char *rel);   /* project-relative -> absolute */
int  app_set_stream(int i, int on);        /* kit sample i: 1 = head + stream, 0 = whole in RAM */
void app_log_streams(void);                /* stream counters to the log */
void strm_task_start(void);                /* strmtask.c: the stream service task */
void cpulog_start(void);                   /* cpulog.c: /CPU.LOG, 1 line per second */
void cpulog_flush(void);
void prefetch_select(void);                /* prefetch.c: DMA voice prefetch, tested and timed */                   /* lines so far to the card (before MENU / USB) */
void app_idle(void);                       /* modal screens: faders, autosave, copies */
void sample_settings(void);
int  app_resample(int src, int dst);       /* kit sample src as frozen -> new WAV in dst; 0 = ok */
int  app_fz_state(int i);                  /* freeze of kit sample i: 0 off, 1 ready, 2 pending, 3 failed */
void app_resample_imported(void);
void app_sample_converted(const char *path);   /* bgcopy: a loaded sample's file was converted */          /* system menu: convert the project's samples in place */                /* scr_sample.c: settings of sample A.sel */
/* project: kit + patterns saved by themselves (1.5 s after a change) */
void app_save_now(void);                   /* write what changed */
#define AUTOSAVE_MS (5 * 60 * 1000)        /* autosave: this long after the first unsaved change */
void app_notice(const char *s);             /* brief message over any screen */
void app_mark_kit(void);                   /* an edit changed the kit (autosave) */
void app_mark_pattern(void);               /* an edit changed the pattern (autosave) */
int  app_save_all(void);                   /* write everything; 0 = ok, bits 1 kit 2 patron 4 proyecto */
void app_sys_menu(void);                   /* save, then the system menu */
void app_main_menu(void);                  /* MENU key: Project / System */
void app_open_project(const char *name);   /* creates it if missing */
void app_close_project(void);              /* save + drop samples */
void app_open_pattern(const char *name);   /* creates it if missing */
void app_pattern_discard(void);            /* current pattern: forget the changes */
void app_pattern_path(char *dst, size_t n, const char *name);
void project_menu(void);                   /* scr_project.c */
void fx_screen(void);                      /* scr_fx.c: the DSP effect (PROJ -> FX) */
void app_fx_apply(void);                   /* the project's effect settings to the DSP */
int  app_ask_name(const char *title, char *buf, size_t n);   /* 1 = usable name */
/* pick from the names in dir (ext ".pat"..., NULL = folders); -1 = none */
int  app_pick(const char *title, const char *dir, const char *ext, const char *current, char *out);
void fmt_secs(char *b, size_t n, uint32_t frames, uint32_t rate);

/* screens */
void home_draw(void);
void home_event(const struct panel_event *e);
/* browser: pick a WAV; returns 1 and the kit path (relative to the library
 * or absolute) in out */
/* scr_tracker.c: TRACK EDIT (tracker library) */
void tracker_init(void);                   /* before audio_start */
int  tracker_stop(void);                   /* 1 = was playing */
struct trk_song *tracker_song(void);
void tracker_pattern_menu(void);
uint32_t tracker_live(void);               /* (k2.1) its screen's live signature: the step playing */
int  tracker_rec_on(void);                 /* REC (edit / record) on */           /* TRACK EDIT pressed on the tracker */
void tracker_draw(void);
void tracker_event(const struct panel_event *e);
void tracker_pad(const struct panel_event *e);     /* REC1-8 on TRACK EDIT */
int  browser_pick(const char *title, char *out, size_t n);

#endif
