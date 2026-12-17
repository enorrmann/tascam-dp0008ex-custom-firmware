/* SPDX-License-Identifier: GPL-3.0-only
 * drumseq host check: SLOOP's own code, unchanged, with three of its calls watched.  The Makefile makes
 * out/ref_sloop.c from sloop/port/sloop.c (SLOOP's compilation unit) with sed:
 *   - before usb_stub.c REF_MIDI_PRE, after it REF_MIDI: MIDI out (a stub there) goes to cap_ref_midi
 *   - before seq.c REF_SEQ_PRE, after it REF_SEQ_POST: seq.c's calls of trk_note_on and click_on go to the
 *     harness's capture (the drum track's notes stop there: its voices are the sounds, not the sequencer; the
 *     synth tracks' and the click go on to SLOOP's own functions, voice.c and drums.c, included before seq.c)
 *   - at the end ref_api.c: the harness's access to SLOOP's state
 * Nothing under sloop/ is written. */
#include "ref_ops.h"

#if defined(REF_MIDI_PRE)
#define midi_out_event ref_unused_midi_out_event
#elif defined(REF_MIDI)
#undef midi_out_event
static void midi_out_event(uint32_t ev) { cap_ref_midi(ev); }
#elif defined(REF_SEQ_PRE)
static void ref_trk_note_on(track_t *t, uint32_t note, uint32_t vel)
{
    if (t == TDRUM) {
        cap_ref_note(note, vel);             /* (the drum voice itself is a sound, out of the check: a sampled kit */
        return;                              /* needs SAMPLES.BIN, and nothing of the sequencer depends on it) */
    }
    trk_note_on(t, note, vel);
}
static void ref_click_on(int accent)
{
    cap_ref_click((uint32_t)accent);
    click_on(accent);
}
#define trk_note_on ref_trk_note_on
#define click_on ref_click_on
#elif defined(REF_SEQ_POST)
#undef trk_note_on
#undef click_on
#endif
