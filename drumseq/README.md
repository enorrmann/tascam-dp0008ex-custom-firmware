# drumseq: SLOOP's drum sequencer as a module

SLOOP's drum-track sequencer taken out of `sloop/core/seq.c` and `drums.c` into one C file that any project
can link. It contains only the sequencer, no sounds: it says which lane to hit, at what velocity and when, and
the host plays the sound.

    dseq.h, dseq.c   the module (C99, integer only, no malloc, no globals; libc: memset, memcpy)
    host/            the check against SLOOP's own code (host/README.md)
    make             out/dseq.o for the ColdFire (-mcpu=5249 -O2 -Wall -Wextra -Werror), and its size
    make check       the host check (~10 s)

**License: GPL-3.0.** The module is derived from SLOOP / Felucca by Leo Kuroshita (@kurogedelic), Hügelton
Instruments, GPL-3.0 (`../sloop/LICENSING-SLOOP.md`, `../sloop/LICENSE`). A project that links it is under
GPL-3.0 too and must keep the attribution.

## What it does

The behaviour is SLOOP 2.8.3's drum track. Over every input of the check (`host/`), it is the same as SLOOP
block for block: the same hits, the same MIDI and the same state.

- **16 lanes**, up to 64 steps (`DSEQ_NSTEP`). On each step, each lane has:
  - a level: normal (the velocity given), ghost 42, soft 72 or hard 127;
  - a ratchet: 1 to 4 hits spread evenly over the step.
- **Per step**:
  - a nudge of ±1/64 of a step, up to half a step either way;
  - a fill condition: always, only in a fill, or never in a fill.
- **LEN** 1..64, **DIV** (1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T, 2 beats, 1 bar, 2 bars), **SWING** (the
  pattern's plus the clock's; MPC 50 % to 75 %, only on straight divisions).
- **Parameter locks** (24): a parameter of the host takes a value on a step and lets go after it. A knob turned
  under a lock sets the new base value.
- **Live recording** (overdub):
  - a hit goes to the step it was heard on, after taking back the key-to-ear latency (`rec_lat`);
  - QUANT OFF keeps the off-grid timing as the step's nudge;
  - a hit recorded just ahead of the playhead is not played twice.
- **Note repeat (rolls)**: up to 4 at once, at 1/8, 1/16, 1/32, 1/32T or 1/64. While recording, a roll is
  written as one hit per step with the ratchet it played.
- **Erase while held**: the lane is cleared from the step playing and from every step entered while held.
  When stopped, it is cleared from every step.
- **Mutes** per lane. **Fills**: held, or armed for the next bar.
- **One step of undo** per session: a recording pass, an erase or an edit.
- **Metronome**: off, while recording, or always; the accent falls on the bar's first beat.
- **Arming**:
  - the first hit is the downbeat;
  - or PLAY counts in one bar first;
  - or, on an empty project, a **free take**: play freely, then REC on the downbeat closes the loop. Its
    length becomes 1, 2 or 4 bars at a tempo within 40..240, and the tempo set is kept when it fits within 3 %.
- **An external clock** (`ext_clock`, `dseq_block_begin_ext`): the host gives the units the master moved in
  this block.
- **Serialisation**: `dseq_pack` / `dseq_unpack`, 812 bytes in a fixed byte order, validated on load.

### What it leaves out (it stays in SLOOP)

- the sounds and the drum voices;
- the synth tracks' sequencing;
- the arranger, sections and song chains;
- MIDI routing: the host sends MIDI from `hit` / `off` (the check rebuilds SLOOP's MIDI OUT that way);
- MIDI clock in and out, which are the clock source and belong to the host;
- the keyboard and its layers (which key is which lane, black keys toggling mutes while erasing, audition);
- the selected-track check before arming;
- the slicer's restart on PLAY.

## How to use it

Time is counted in **units**: one sample at 1 BPM. A beat is `fs × 60` units at any tempo, and the clock moves
`n × BPM` units per block of `n` samples. Each block:

    dseq_block_begin(d, n);    requests (PLAY, STOP, take REC), the count-in, the fill bar
    ...                        the block's keys: dseq_hit / dseq_roll_on / dseq_roll_off / dseq_erase_on / _off
    dseq_block_end(d);         the steps, ratchets, metronome, rolls; the clock moves on

Or call `dseq_tick(d, n)` when nothing is played by hand. Events fire at the start of the block, so the timing
resolution is the block (SLOOP uses 32 samples). Edits to the pattern (`dseq_step_set`, `dseq_lock_set`…) can
be made at any time from the same context, or from the UI under the host's lock.

**Where things live** (PORTING.md rule 19):

- `dseq_t` (336 B) and `dseq_clock_t` (20 B) are touched every block, so they belong in SRAM.
- `dseq_pat_t` (820 B), `dseq_undo_t` (712 B) and `dseq_take_t` (772 B) are read once per step at most, so
  they belong in SDRAM.
- The code is about 10.6 KB of ColdFire text. Only `dseq_block_begin`, `dseq_block_end` and what they call
  are hot.

### Example (a sketch): a pattern driving drum_machine's sample kit

```c
#include "dseq.h"
#include "engine.h"                      /* drum_machine: engine_trigger, engine_render */

static dseq_pat_t pat;                   /* cold: SDRAM */
static dseq_undo_t undo;
static dseq_take_t take;
static dseq_clock_t clk;                 /* hot: SRAM */
static dseq_t seq;

static void on_hit(void *ctx, uint32_t lane, uint32_t vel, uint32_t lvl, uint32_t kind)
{
    (void)ctx, (void)lvl, (void)kind;
    engine_trigger((int)lane, (int)vel, 0);       /* the kit's sample for the lane (a table of the host's) */
}
static void on_click(void *ctx, uint32_t accent) { (void)ctx; engine_trigger(CLICK_SLOT, accent ? 127 : 80, 0); }

static const dseq_io_t io = { .hit = on_hit, .click = on_click };  /* no locks, no MIDI: the rest may be 0 */

void drums_init(uint32_t fs)
{
    uint32_t s;
    dseq_clock_init(&clk, fs);
    clk.bpm = 120;
    dseq_pat_init(&pat);                          /* 16 steps of 1/16 */
    dseq_init(&seq, &pat, &clk, 1, &io, &undo, &take);   /* 1: this sequencer moves the clock */
    for (s = 0; s < 16; s += 4)
        dseq_step_set(&seq, s, 0, DSEQ_LV_NORM, 0);      /* kick on every beat */
    dseq_step_set(&seq, 4, 2, DSEQ_LV_NORM, 0);          /* snare on 2 and 4 */
    dseq_step_set(&seq, 12, 2, DSEQ_LV_HARD, 1);         /* (a hard double on 4) */
    for (s = 2; s < 16; s += 4)
        dseq_step_set(&seq, s, 4, DSEQ_LV_SOFT, 0);      /* hat on the offbeats */
    seq.click_mode = DSEQ_CLICK_REC;
    dseq_play(&seq);
}

void audio_render(int32_t *lr, uint32_t frames)          /* the host's render, in 32-sample blocks */
{
    while (frames) {
        uint32_t n = frames > 32u ? 32u : frames;
        dseq_block_begin(&seq, n);
        /* pads pressed since the last block: dseq_hit(&seq, lane, DSEQ_LV_NORM) (recorded when seq.rec is set) */
        dseq_block_end(&seq);
        engine_render(lr, n);                            /* the hits fired above start in this block */
        lr += 2 * n;
        frames -= n;
    }
}
```

For jt4000 or echofield, the same applies:

- `on_hit` plays their own voice (a drum engine on a part, a sample, a grain burst).
- The block loop sits around their render.
- With their own sequencer, both can share one `dseq_clock_t`: one of them moves it (`own_clock = 1`) and the
  other follows (`own_clock = 0`).
- MIDI out: send note-on in `hit` (`dseq_gm_note(lane)`, channel 10) and note-off in `off`, as SLOOP does.
  `off(ctx, -1)` means everything the sequencer sent so far ends (a new step, STOP); `off(ctx, lane)` means a
  roll on that lane ended.
- Parameter locks: `param_get`, `param_set`, `lockable` and `clamp` map the lock's parameter id to the host's
  parameters.
- Saving: `dseq_pack` into a `DSEQ_PACK_SIZE` buffer, then write it to the project file. Loading: `dseq_unpack`
  after `dseq_locks_restore` (the old pattern's locks let go first).
