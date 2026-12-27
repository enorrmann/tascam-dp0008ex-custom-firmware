/*
 * Polyphonic sample playback engine.
 *
 * Voices: pitch / speed (sample rate conversion with linear interpolation),
 * transposition in semitones + cents, reverse, start / end points, loop
 * points, ADSR envelope, velocity sensitivity, constant-power pan, choke
 * groups, configurable polyphony with voice stealing (stolen voices fade in
 * ~1.5 ms, no clicks), int32 mix with a soft clipper on the master.
 *
 * Real-time rules: engine_render() never allocates, never blocks and never
 * touches files.  Other tasks talk to it through a lock-free command queue
 * (single producer: the UI task).
 */
#ifndef ENGINE_H
#define ENGINE_H

#include "dm.h"

#define ENG_BLOCK   256             /* internal block, frames */
#define ENG_FS      0x7fffff        /* full scale of the output (24-bit in int32) */

struct engine_meters {
    uint16_t clips;                 /* samples that hit the soft clipper */
    uint8_t  voices;                /* active voices now */
    uint8_t  trig;                  /* bit p = a sample of pad position p triggered */
    uint16_t shed;                  /* voices the CPU guard dropped since the last read */
};

void engine_init(uint32_t rate);
void engine_set_kit(struct kit *k);         /* call with sync (or before audio starts) */
/* event source (the tracker player), called once per render block (audio
 * context); an event's gate (frames) ends the note in every mode */
typedef void (*engine_src_fn)(void *ctx, uint32_t frames, dm_emit_fn emit, void *ectx);
void engine_set_source(engine_src_fn fn, void *ctx);   /* before audio starts */
void engine_render(int32_t *lr, uint32_t frames);   /* audio context */
/* CPU guard: with a clock (microseconds) the render measures itself and,
 * when it nears real time, drops the costliest voice and caps the
 * polyphony for a while (engine.c, cpu_guard).  No clock = no guard. */
typedef uint32_t (*engine_clock_fn)(void);
void engine_set_clock(engine_clock_fn fn);
/* same + the effect send bus (each sample's "send" level, post volume /
 * pan and master; send may be 0) */
int engine_render_send(int32_t *lr, int32_t *send, uint32_t frames);   /* (k2.1) 0: silence, nothing written */
/* what the send bus carries: 1 = stereo x "send" (reverb), 2 = stereo x
 * "send2" (delay), 3 = L mono x send, R mono x send2 (both effects),
 * 4 = insert: the whole output (post master) and the dry output silent */
void engine_set_send_mode(int m);
void engine_set_running(int on);            /* platform: render is being called */

/* UI side: queued, applied at the start of the next block */
void engine_trigger(int inst, int vel, int pitch);   /* kit sample 0..size-1: pad / preview */
/* browser preview: inst ENG_PREVIEW plays this slot (not part of the kit);
 * engine_preview(0) stops it.  Waits until applied (the slot's sample can
 * be dropped after). */
#define ENG_PREVIEW DM_KIT_CAP
void engine_preview(const struct kit_slot *ks);
/* Freeze: render one note of ks (C-4, velocity 127, unity gain, centred)
 * as it sounds with its settings now, into out (int16, ch = 1 or 2
 * interleaved, engine rate), at most cap frames.  hold = frames the note
 * is held in gate / loop / wave / grain modes (no release: it is applied
 * live); one-shot runs until the voice ends.  ks->smp must be whole in
 * RAM.  UI task only; returns the frames written. */
uint32_t engine_freeze_render(const struct kit_slot *ks, int16_t *out, int ch, uint32_t cap, uint32_t hold);
void engine_note_off(int inst);
/* as the sequencer plays it: note-off after gate frames (then the release),
 * chan = mono channel (a new note there ends the previous one), 0 = none;
 * chan | ENG_NOCUT: joins the channel's notes instead (the rest of a chord) */
#define ENG_NOCUT 0x80
void engine_trigger_gate(int inst, int vel, int pitch, uint32_t gate, int chan);
/* a wavetable table is going away: voices reading it stop (+ waits) */
void engine_kill_table(const void *t);
void engine_set_master(int vol);            /* 0..127 */
void engine_set_poly(int n);                /* 1..DM_MAX_VOICES-4 */
void engine_kill_all(void);
void engine_fade_all(void);                 /* every sounding voice out in ~1.5 ms (STOP) */
void engine_kill_sample(const struct sample *s);   /* + waits until applied */
void engine_sync(void);                     /* wait until the queue is applied */
void engine_meters(struct engine_meters *m);       /* read and reset (no level meters: no room on screen) */
int  engine_voices(void);                   /* active voices now */
int  engine_filter_groups(void);            /* chords sharing one filter, last segment (tests) */
uint32_t engine_grain_ms10(int k);          /* grain size setting 0..127 -> tenths of ms */

/* Prefetch: the frames each voice will read in the next segment are
 * copied into fast memory while the previous voice is mixed.  start(dst,
 * src, bytes) begins the copy and returns where src[0] will be in dst
 * (it may align); wait() returns 0 when done, else the prefetch is turned
 * off.  bytes = size of each of the two buffers.  On the unit: DMA3 from
 * SDRAM into on-chip SRAM1. */
typedef const void *(*engine_pf_start_fn)(void *dst, const void *src, uint32_t bytes);
typedef int (*engine_pf_wait_fn)(void);
void engine_set_prefetch(engine_pf_start_fn start, engine_pf_wait_fn wait, int16_t *buf0, int16_t *buf1,
                         uint32_t bytes);
void engine_prefetch_on(int on);
/* test (system menu "Env"): 0 = no ADSR, voices at full level, note-off =
 * short fade; for new notes */
void engine_set_env(int on);
/* a volume / pan setting of the kit changed: sounding voices pick it up
 * (they reread the settings only after this) */
void engine_params_changed(void);
int  engine_env_on(void);
int  engine_prefetch_state(uint32_t *hits);   /* 1 = on */

/* platform hook: sleep about 1 ms (engine_sync) */
void dm_sleep_ms(uint32_t ms);

#endif
