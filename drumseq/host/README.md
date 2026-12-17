# drumseq host check

Proves that the module (`../dseq.c`) sequences exactly as SLOOP's drum track does. It runs SLOOP's own code
and the module side by side on the same input.

    make            out/dseqtest, and the module built for the ColdFire (-Wall -Wextra -Werror)
    make run        the check: SEEDS=16 BLOCKS=400000 by default (~10 s)
    make mutate     the check checked (mutate.sh): small changes to a copy of the module must all be caught
    make clean

It needs SLOOP's generated tables (`../../sloop/build/gen/felucca_tables.h`: `make` in `sloop/` once).
Nothing under `sloop/` is written; its sources are read at build time.

## How

SLOOP's side is SLOOP itself, not a copy. The Makefile makes `out/ref_sloop.c` from
`sloop/port/sloop.c` (the unity build: every file of `core/` and `port/`) with sed. Every sed must apply, or
the build stops. Three calls are watched (`ref_hooks.h`):

| SLOOP's call | goes to |
|---|---|
| `trk_note_on` on the drum track (in `seq.c`) | the harness (GM note, velocity); the drum voice is not started, sounds are out of scope |
| `click_on` (in `seq.c`) | the harness, then SLOOP's click |
| `midi_out_event` (a stub on the DP-008EX) | the harness: MIDI OUT, set to SEQ, drums on channel 10 |

`ref_api.c` is appended to that unit. It is the harness's access to SLOOP's statics: edits through SLOOP's
own functions (`dstep_set`, `sl_dstep_toggle`, `lock_set`, `step_fill_set`, `sl_undo`, `sl_clear`,
`transport_req`, `rec_wait`…), a block (`fm1_in` keys and buttons, then `events_block(32)`), and a snapshot
of the state.

`dseqtest.c` drives both with one random stream:

- SLOOP gets panel keys and buttons. The erase layer is bit 3, the roll layer bit 4, REC and PLAY (which
  close or drop a free take) bits 0 and 1, and the ghost and hard levels bits 8 and 9.
- The module gets the same keys and buttons, the way SLOOP's `key_down` and `key_up` route them:
  `dseq_hit`, `dseq_roll_on`/`off`, `dseq_erase_on`/`off`, `dseq_take_close`/`drop`.
- The module's MIDI OUT is rebuilt from its `hit` and `off` callbacks the way `seq_out_on`/`off` do it, so
  the MIDI stream is compared too.

After every block these must be equal:

- the hits, the MIDI notes and the clicks;
- the transport and recording state (playing, rec, armed, count-in, free take and its bars);
- the clock (beat and position);
- the step playing and the pass;
- the pattern (steps, nudges, fills, locks, LEN, DIV, swing);
- the drum track's lockable parameters as the locks leave them.

The first difference stops the run and prints the last edits.

The runs:

1. **The helpers**: `dseq_lvl_vel`, `dseq_vel_lvl`, `dseq_gm_note` and `dseq_gm_lane`, against `drums.c`, for
   every input.
2. **163 free takes**: lengths from 40 blocks up to the 24 s limit, and tempos swept over 40..240. Each is
   closed by REC and then played for 8 s, which covers the fit to 1, 2 or 4 bars, the tempo it sets and the
   quantised or off-grid placement.
3. **Random sessions** (`SEEDS` x `BLOCKS`). They cover PLAY/STOP and MIDI START, steps, levels, ratchets,
   nudges, fills (held, next bar), locks and the knobs under them, LEN, DIV, swing (track and global), tempo,
   roll rate, the metronome, overdub (quantised or not), arming (free take, count-in), keys played, rolled
   and erased, mutes, undo, clear, and a pack/unpack round trip.
   - Every 4th session is lock-heavy.
   - Every 4th, from the 2nd, runs on an external clock: SYNC on, the MIDI clock moving half to twice the
     tempo each block.

Each run is a child process, so SLOOP's statics start fresh.

## Result (2026-12-14)

    $ make run                                   (8.5 s)
    helpers (lvl_vel, vel_lvl, GM notes): the same
    free takes: 163 the same (closed into 1 bar 35, 2 bars 28, 4 bars 76; no tempo fits 24)
    seed 1: 400000 blocks (9.7 min) the same; hits step 4537 ratchet 338 roll 1302 live 6216, clicks 319, count-in
      blocks 4352, recording blocks 104157, fill-skip blocks 3238, lock writes 201, undos 189, erase keys 163,
      takes 1 bar 7 2 bars 4 4 bars 0 dropped 14, packed back 98
    seed 2: … (external clock: no count-in)
    …
    same: 16 sessions x 400000 blocks

That is 2.6 hours of play compared block for block, and no difference.

`make mutate` ends with `caught 16 of 16`. Each of its changes (swing, swing on triplets, the recording
latency, the click accent, a velocity threshold, the take's kept tempo, a DIV change, the nudge clamp, a
level's velocity, a roll's ratchet, a lock letting go, a lock's base, the fill condition, the fill bar, the
erase undo, the count-in's beats) is caught by the check.

## Not compared

- **The keyboard and layer mapping** (`lane_of_key`, the black keys toggling mutes while erasing,
  audition). These are SLOOP's UI. The harness maps keys to lanes as SLOOP does, but the module never sees
  keys.
- **Block sizes other than 32 and rates other than 22.05 kHz.** SLOOP only runs at those. The module takes
  `n` and `fs` as parameters and its arithmetic is the same.
- **The external clock's own logic** (pulse smoothing, the catch-up cap). That is the clock source, which is
  the host's job. The module is given the units SLOOP's source produced in each block.
