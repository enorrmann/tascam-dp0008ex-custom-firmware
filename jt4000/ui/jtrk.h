/* TRACK EDIT on the JT-4000: the shared tracker (../tracker) on the JT engine (jtrk.c) */
#ifndef JTRK_H
#define JTRK_H
#include <stdint.h>

struct panel_event;

/* what the tracker plays: the JT engine (jtrk_jt) or a ported engine in its
 * tracker mode (xeng_ui.c xui_trk_out) */
struct jtrk_out {
    void (*on)(int midi, int vel, int track, int chord);   /* audio context: a note starts, vel 1..127;
                                              * chord: with the track's note before, the same instant */
    void (*off)(int midi);                   /* audio context */
    int (*render)(int32_t *lr, int32_t *send, uint32_t frames);   /* (k2.1) 0: silence, nothing written */
    void (*live)(int midi, int on);          /* UI task: a pad played straight */
    void (*tempo)(int bpm, int restart);     /* audio context, optional: the tracker's tempo while it plays,
                                              * restart = its step 0 starts now */
    uint32_t gran;                           /* events land on multiples of this many frames (1: exact) */
};
extern const struct jtrk_out jtrk_jt;

void jtrk_init(uint32_t rate);              /* after the card is up: opens the last pattern */
int jtrk_render(const struct jtrk_out *o, int32_t *lr, int32_t *send, uint32_t frames);   /* audio: tracker + engine;
                                                         * (k2.1) 0: silence, nothing written */
void jtrk_target(const struct jtrk_out *o);   /* UI task: who the pads' straight notes go to (0 = JT) */
void jtrk_draw(void);
void jtrk_event(const struct panel_event *e);
void jtrk_pad(int pad, int midi_note, int press);
void jtrk_pattern_menu(void);
void jtrk_save(void);
void jtrk_poll_save(void);
void jtrk_play(void);
int  jtrk_stop(void);                       /* 1 = it was playing and stops */
int  jtrk_playing(void);
int  jtrk_step(void);                       /* -1 stopped */
int  jtrk_rec_on(void);
int  jtrk_length(void);
int  jtrk_bpm(void);
const char *jtrk_name(void);
#endif
