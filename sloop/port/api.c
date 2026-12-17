/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: port/sloop_api.h over SLOOP's core (included last by port/sloop.c: everything static
 * is in scope). */
#include "sloop_api.h"

_Static_assert((int)SL_P_COUNT == (int)P_COUNT && (int)SL_P_E0 == (int)P_E0 && (int)SL_P_LPOL == (int)P_LPOL, "sloop_api.h P_* as core.h");
_Static_assert((int)SL_G_TXDUCK == (int)G_TXDUCK && (int)SL_G_DRDLY == (int)G_DRDLY, "sloop_api.h G_* as core.h");
_Static_assert(SL_FS == FS && SL_NTRK == NTRK && SL_DRUM == TRK_DRUM && SL_NSTEP == NSTEP, "sloop_api.h as core.h");
_Static_assert((int)SL_L_REC == (int)SB_REC && (int)SL_L_ROLL == (int)SB_ROLL, "the layers as model.c");
_Static_assert(FXP_N == SL_FXP_N, "the DSP's parameters");

static uint32_t ms_frac;

/* (DP-008EX) a voice's cycles a block by engine until the chip has measured it (CPU.LOG "eng", 2026-12-12/14;
 * FORMANT, DRAWBAR, GRAIN, NOISE: the bench's instructions x 2.3, rounded up); core/voice.c voice_cost_cap */
static const uint32_t VCOST0[NENGINES] = {
    10500, 8800, 7400, 4400, 11000, 26000, 12000, 8000, 26000, 15600, 41500, 11500,
};
_Static_assert(NELEM(VCOST0) == NENGINES && NENGINES == 12, "VCOST0: one per engine");

void sl_init(void)
{
    /* SRAM1 is not cleared at boot (NOLOAD): the buffers moved there from SRAM0 (port/README: the SRAM) */
    memset(drum_buf, 0, sizeof drum_buf);
    memset(acc, 0, sizeof acc);
    memset(part_buf, 0, sizeof part_buf);
    memset(ds_buf, 0, sizeof ds_buf);
    memset(sl_dbuf, 0, sizeof sl_dbuf);
    memset(sl, 0, sizeof sl);
    memset(&djf, 0, sizeof djf);
    memset(tflt, 0, sizeof tflt);
    memset(&lim_dac, 0, sizeof lim_dac);
    memset(ins, 0, sizeof ins);
    lim_dac.env = LIM_T, lim_dac.g = 32768;
    memcpy(eng_vcost, VCOST0, sizeof VCOST0);
#if defined(__mcoldfire__)
    slk_tables(SINE, IMA_STEP, IMA_IDX, TANH_Q15);
    slk_select();                                /* port/slk.h: the EMAC loops checked on the chip, or the integer */
#endif
    if (!SMP_DATA)
        SMP_DATA = (const uint8_t *)sl_user_none;    /* (never read: no zone before the samples are set) */
    sl_defaults();
    sl_layers_init();
    bank_resolve();
    arr_defaults(&arrangement);
}

/* ---- audio */
void sl_render(int32_t *lr, int32_t *send, int32_t *aux, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > CTL ? CTL : frames;
        if (voices_over())
            shed_voice();                       /* (one a block: it fades out over KILL_BLOCKS) */
        mix_render(lr, send, aux, n);
        lr += 2u * n, send += 2u * n, frames -= n;
        if (aux)
            aux += n;
        ms_frac += n * 1000u;
        while (ms_frac >= FS)
            ms_frac -= FS, fm1_ms++;
    }
}
void sl_post(int32_t *lr, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > CTL ? CTL : frames;
        mix_post(lr, n);
        lr += 2u * n, frames -= n;
    }
}
_Static_assert((int)SL_PR_N == (int)SLP_N && (int)SL_PR_OUT == (int)SLP_OUT, "sl_prof: port/plat.h's sections");
void sl_prof(uint32_t *us) { memcpy(us, sl_prof_us, sizeof sl_prof_us); }
_Static_assert(NENGINES <= 16 && SLE_N == SL_EP_N, "sl_ep: port/plat.h");
void sl_eprof(uint32_t *t, uint32_t *n, uint32_t *ph)
{
    memcpy(t, sl_ep.t, sizeof sl_ep.t), memcpy(n, sl_ep.n, sizeof sl_ep.n), memcpy(ph, sl_ep.ph, sizeof sl_ep.ph);
}
const char *sl_engine_name_i(int e) { return (unsigned)e < NENGINES ? ENGINES[e]->name : "?"; }
int sl_voices(int tr)
{
    uint32_t i, n = 0;
    if ((uint32_t)tr % NTRK == TRK_DRUM) {
        for (i = 0; i < NDRUM; i++)
            n += drums.v[i].active;
    } else {
        for (i = 0; i < NVOICE; i++)
            n += trk[(uint32_t)tr % NTRK].v[i].active;
    }
    return (int)n;
}
void sl_poll(void) { fm6_poll(); }          /* (the FM-1's ui_input calls it each frame) */
void sl_shed(uint32_t v) { voice_budget = v && v < NVOICE ? v : NVOICE; }
void sl_vcap(uint32_t cycles) { voice_cost_cap = cycles ? cycles : 0xFFFFFFFFu; }
uint32_t sl_vcost_now(void) { return voices_cost(); }
uint32_t sl_vcost(int engine) { return eng_vcost[(uint32_t)engine % NENGINES]; }
/* each engine's voice cost from what it took since the last call (sl_ep): up at once, down by a quarter a call
 * (a held chord's blocks and a note-on's are both in it). The engines' cycles since the last call */
uint32_t sl_vcost_update(void)
{
    static uint32_t t0[16], n0[16];
    uint32_t k, all = 0;
    for (k = 0; k < NENGINES; k++) {
        uint32_t dt = sl_ep.t[k] - t0[k], dn = sl_ep.n[k] - n0[k];
        t0[k] = sl_ep.t[k], n0[k] = sl_ep.n[k];
        all += dt;
        if (dn >= 8u) {
            uint32_t c = dt / dn * 16u, e = eng_vcost[k];
            eng_vcost[k] = c > e ? c : e - (e - c) / 4u;
        }
    }
    return all * 16u;
}
void sl_master(int v)
{
    uint32_t k10 = (uint32_t)clamp(v, 0, 127) * 1024u / 127u;   /* (main.c: the knob 0..1023, squared) */
    song.master_q12 = (k10 * k10) >> 8;
}

/* ---- parameters */
static const param_desc_t *sl_desc(int tr, int id, int16_t **vp)
{
    track_t *t = &trk[(uint32_t)tr % NTRK];
    if (id & SL_GLOBAL) {
        uint32_t g = (uint32_t)id & 0xFFu;
        if (g >= G_COUNT)
            return 0;
        *vp = &song.g[g];
        return &GP[g];
    }
    if ((uint32_t)id >= P_COUNT)
        return 0;
    if (is_drum(t) && id >= P_E1 && id <= P_E7)
        return 0;
    *vp = &t->p[id];
    return track_desc(t, (uint32_t)id);
}
int sl_pinfo(int tr, int id, sl_pinfo_t *i)
{
    int16_t *vp;
    const param_desc_t *d = sl_desc(tr, id, &vp);
    if (!d || d->max == d->min)
        return 0;
    i->label = d->label;
    i->min = d->min, i->max = d->max;
    i->list = d->names != 0;
    return 1;
}
int sl_get(int tr, int id)
{
    int16_t *vp;
    return sl_desc(tr, id, &vp) ? *vp : 0;
}
void sl_set(int tr, int id, int v)
{
    int16_t *vp;
    const param_desc_t *d = sl_desc(tr, id, &vp);
    if (!d)
        return;
    *vp = (int16_t)clamp(v, d->min, d->max);
}
void sl_set127(int tr, int id, int v)
{
    int16_t *vp;
    const param_desc_t *d = sl_desc(tr, id, &vp);
    int32_t r;
    if (!d)
        return;
    r = d->max - d->min;
    *vp = (int16_t)(d->min + (r * clamp(v, 0, 127) + 63) / 127);
}
void sl_fmt(int tr, int id, char *out, int n)
{
    int16_t *vp;
    const param_desc_t *d = sl_desc(tr, id, &vp);
    char v[16];
    const char *u;
    uint32_t a, b;
    if (!d || n < 2) {
        if (n > 0)
            out[0] = 0;
        return;
    }
    v[0] = 0;
    param_format(d, *vp, v, &u);
    for (a = 0; v[a] && a + 1u < (uint32_t)n; a++)
        out[a] = v[a];
    for (b = 0; u && u[b] && a + 1u < (uint32_t)n; b++)
        out[a++] = u[b];
    out[a] = 0;
}

/* ---- tracks, sounds */
int sl_sel(void) { return song.sel; }
void sl_select(int t)
{
    song.sel = (uint8_t)((uint32_t)t % NTRK);
    rec_follow(song.sel);
}
const char *sl_engine_name(int t) { return is_drum(&trk[t % NTRK]) ? "DRUMS" : ENGINES[trk[t % NTRK].eng_req % NENGINES]->name; }
int sl_sound_n(void) { return (int)NBANK; }
const char *sl_sound_name(int i) { return (uint32_t)i < NBANK ? BANK[i].name : ""; }
const char *sl_sound_kind(int i) { return (uint32_t)i < NBANK ? BANK_KIND[BANK[i].kind] : ""; }
int sl_sound_pos(int t) { return bank_pos(&trk[(uint32_t)t % NTRK]); }
void sl_sound_load(int t, int i) { bank_load(&trk[(uint32_t)t % NTRK], (uint32_t)i); }
int sl_kit_n(void) { return (int)DRUM_KITS; }
const char *sl_kit_name(int i) { return (uint32_t)i < DRUM_KITS ? DRUM_KIT_NAMES[i] : ""; }
void sl_engine_step(int t, int d)
{
    track_t *p = &trk[(uint32_t)t % NTRK];
    if (!is_drum(p))
        set_engine_of(p, (p->eng_req + (d > 0 ? 1u : NENGINES - 1u)) % NENGINES);
}
void sl_sound_init(int t)
{
    track_t *p = &trk[(uint32_t)t % NTRK];
    if (!is_drum(p))
        set_engine_of(p, p->eng_req);
}

/* ---- playing */
void sl_key(int k, int down)
{
    uint32_t b = 1u << ((uint32_t)k % 27u);
    if (down)
        fm1_in.notes |= b;
    else
        fm1_in.notes &= ~b;
}
int sl_key_of_white(int w) { return (int)key_of_lane((uint32_t)w & 15u); }
void sl_layer(int l, int down)
{
    uint32_t b = 1u << (uint32_t)l;
    if (down)
        fm1_in.buttons |= b;
    else
        fm1_in.buttons &= ~b;
}
void sl_octave(int d) { song.octave = (int8_t)(d ? clamp(song.octave + d, -3, 3) : 0); }
int sl_octave_get(void) { return song.octave; }
const char *sl_punch_name(int k)
{
    int32_t fx = punch_fx_of_key((uint32_t)k);
    return fx >= 0 && fx < (int32_t)PUNCH_NFX ? PUNCH_NAME[fx] : 0;
}
int sl_punch_on(void) { return punch.cur; }

/* ---- transport */
void sl_play(void)
{
    if (!song.playing && arrangement_enabled && !arr_valid(&arrangement, arrangement_ready()))
        arrangement_enabled = 0;                      /* (a song of empty sections: the loop) */
    if (!ft_owns_press())
        transport_req = song.playing ? 2 : 1;
}
void sl_stop(void)
{
    if (!song.playing && !rec_wait && !ft_on)
        panic_req = (1u << NTRK) - 1u;
    transport_req = 2;
}
void sl_rec(void) { rec_toggle(); }
int sl_playing(void) { return song.playing; }
int sl_rec_state(void) { return ci_on ? 4 : ft_on ? 3 : song.rec ? 2 : rec_wait ? 1 : 0; }
uint32_t sl_pos(int t) { return trk[(uint32_t)t % NTRK].seq_idx; }
void sl_mute(int t)
{
    track_t *p = &trk[(uint32_t)t % NTRK];
    p->p[P_MUTE] = (int16_t)!p->p[P_MUTE];
}
int sl_muted(int t) { return trk[(uint32_t)t % NTRK].p[P_MUTE] != 0; }
int sl_undo(void)
{
    track_t *t;
    int16_t len;
    uint32_t i;
    if (!undo.valid)
        return 0;
    t = &trk[undo.trk % NTRK];
    fm1_irq_off();
    for (i = 0; i < NSTEP; i++) {
        step_t x = TSQ(t)->step[i];
        int8_t m = TSQ(t)->micro[i];
        TSQ(t)->step[i] = undo.st[i];
        undo.st[i] = x;
        TSQ(t)->micro[i] = undo.micro[i];
        undo.micro[i] = m;
    }
    len = t->p[P_SLEN];
    t->p[P_SLEN] = undo.len;
    undo.len = len;
    undo.undone = (uint8_t)!undo.undone;
    fm1_irq_on();
    sync_reload = 1;
    return 1;
}
void sl_clear(int t)
{
    track_t *p = &trk[(uint32_t)t % NTRK];
    undo_mark(p, (undo_sess += 4u) | 3u);
    fm1_irq_off();
    track_defaults_steps(p);
    p->nheld = 0;
    p->arp_phys = 0;
    fm1_irq_on();
}
int sl_sounding(int t)
{
    uint32_t i, n = 0;
    if ((uint32_t)t >= NPART)
        return 0;
    for (i = 0; i < NVOICE; i++)
        n += trk[t].v[i].active && trk[t].v[i].gate;
    return (int)n;
}
uint32_t sl_msg(void)
{
    uint32_t m = 0;
    if (rec_go)
        rec_go = 0, m |= SL_M_REC;
    if (ft_bars)
        m |= SL_M_TAKE;
    if (sync_reload || sl_force)
        sync_reload = 0, sl_force = 0, m |= SL_M_RELOAD;
    return m;
}
int sl_take_bars(void)
{
    int b = ft_bars;
    ft_bars = 0;
    return b;
}

/* ---- steps */
int sl_slen(int t) { return (int)trk_len(&trk[(uint32_t)t % NTRK]); }
uint32_t sl_dstep(int s) { return dstep_mask(&TSQ(TDRUM)->dstep[(uint32_t)s % NSTEP]); }
void sl_dstep_toggle(int s, int lane)
{
    dstep_t *d = &TSQ(TDRUM)->dstep[(uint32_t)s % NSTEP];
    fm1_irq_off();
    if (dstep_has(d, (uint32_t)lane & 15u))
        dstep_clr(d, (uint32_t)lane & 15u);
    else
        dstep_set(d, (uint32_t)lane & 15u, LV_NORM, 0);
    fm1_irq_on();
}
int sl_step_notes(int t, int s, uint8_t *notes)
{
    const step_t *st = &trk_sq[(uint32_t)t % NPART].step[(uint32_t)s % NSTEP];
    uint32_t k;
    if (st->time == ST_TIE)
        return -1;
    if (st->time != ST_NOTE)
        return 0;
    for (k = 0; k < st->n && k < 4u; k++)
        notes[k] = st->note[k];
    return (int)k;
}
void sl_step_clear(int t, int s)
{
    track_t *p = &trk[(uint32_t)t % NPART];
    undo_mark(p, (undo_sess += 4u) | 3u);
    fm1_irq_off();
    memset(&TSQ(p)->step[(uint32_t)s % NSTEP], 0, sizeof(step_t));
    TSQ(p)->step[(uint32_t)s % NSTEP].time = ST_REST;
    fm1_irq_on();
}
void sl_step_add(int t, int s, int note)
{
    track_t *p = &trk[(uint32_t)t % NPART];
    fm1_irq_off();
    step_add(p, (uint32_t)s % NSTEP, (uint32_t)note & 127u, 100u, LV_NORM, 0);
    fm1_irq_on();
}
int sl_last_note(int t) { (void)t; return last_note; }
const char *sl_lane_name(int l) { return LANE_SHORT[(uint32_t)l % DRUM_LANES]; }

/* ---- the project */
uint32_t sl_project_size(void) { return sizeof(project_t); }
void sl_project_get(void *buf)
{
    fm1_irq_off();
    proj_capture((project_t *)buf);
    fm1_irq_on();
}
static project_t sl_tmp;
int sl_project_put(const void *buf, uint32_t n)
{
    if (!proj_import(&sl_tmp, buf, (int)n))
        return -1;
    project_apply(&sl_tmp);
    return 0;
}
void *sl_section(int s) { return &proj_slot[(uint32_t)s & 3u]; }
int sl_section_ok(int s) { return proj_ok(&proj_slot[(uint32_t)s & 3u]); }
void sl_section_store(int s) { section_store((uint32_t)s); }
int sl_section_load(int s) { return section_load((uint32_t)s); }
void sl_section_clear(int s)
{
    memset(&proj_slot[(uint32_t)s & 3u], 0, sizeof(project_t));
    if (live_sec == s)
        live_sec = -1;
    sec_dirty |= (uint8_t)(1u << ((uint32_t)s & 3u));
}
int sl_live_section(void) { return live_sec; }
uint32_t sl_sections_dirty(void)
{
    uint32_t d = sec_dirty;
    sec_dirty = 0;
    return d;
}
void sl_new_project(void)
{
    uint32_t i;
    transport_req = 2;
    panic_req = (1u << NTRK) - 1u;
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        undo_mark(t, (undo_sess += 4u) | 3u);
        fm1_irq_off();
        if (i < NPART)
            sound_change(t);
        track_defaults(t);
        if (i < NPART) {
            set_engine_of(t, TRK_DEF[i][0]);
            apply_preset_to(t, TRK_DEF[i][1]);
        }
        fm1_irq_on();
    }
    TDRUM->p[P_E0] = DRUM_DEFAULT_KIT;
    memset(drum_tune, 0, sizeof drum_tune);
    memset(drum_dec, 0, sizeof drum_dec);
    drum_mute = 0;
    for (i = 0; i < G_COUNT; i++)
        if (i != G_SLOT && i != G_DRCH && i != G_SYNC && i != G_MIDI && i != G_ROUTE && (i < G_CH1 || i > G_CHOTH) &&
            i != G_BEND && i != G_FXCH && i != G_DRMAP && i != G_RMCH && i != G_CLKOUT && i != G_FXFADE)
            song.g[i] = GP[i].def;
    song.solo = 0;
    song.octave = 0;
    sync_reload = 1;
}
int sl_song_on(void) { return arrangement_enabled; }
void sl_song(int on)
{
    if (song.playing)
        return;
    arrangement_enabled = (uint8_t)(on && arr_valid(&arrangement, arrangement_ready()));
}
uint32_t sl_hash(void)
{
    static project_t h;
    sl_project_get(&h);
    return proj_sum(&h) ^ proj_hash(&arrangement, sizeof arrangement);
}
/* the song (the arranger's order of sections) */
int sl_arr_n(void) { return arrangement.count; }
void sl_arr_set_n(int n) { arrangement.count = (uint8_t)clamp(n, 1, ARR_STEPS); }
int sl_arr_scene(int i) { return arrangement.entry[(uint32_t)i % ARR_STEPS].scene; }
int sl_arr_bars(int i) { return arrangement.entry[(uint32_t)i % ARR_STEPS].bars; }
void sl_arr_edit(int i, int scene, int bars)
{
    arr_entry_t *e = &arrangement.entry[(uint32_t)i % ARR_STEPS];
    e->scene = (uint8_t)clamp(scene, 0, ARR_SCENES - 1);
    e->bars = (uint8_t)clamp(bars, 1, 64);
}
int sl_arr_loop(void) { return arrangement.loop; }
void sl_arr_set_loop(int on) { arrangement.loop = (uint8_t)!!on; }
int sl_arr_at(int *bar)
{
    if (!arrangement_clock.running)
        return -1;
    *bar = arrangement_clock.bar;
    return arrangement_clock.index;
}
uint32_t sl_arr_size(void) { return sizeof arrangement; }
void *sl_arr_data(void) { return &arrangement; }
void sl_arr_fix(void)
{
    uint32_t i, ok = arrangement.count >= 1u && arrangement.count <= ARR_STEPS && arrangement.loop <= 1u;
    for (i = 0; ok && i < arrangement.count; i++)
        ok = arrangement.entry[i].scene < ARR_SCENES && arrangement.entry[i].bars >= 1u && arrangement.entry[i].bars <= 64u;
    if (!ok)
        arr_defaults(&arrangement);
}

/* ---- the DSP */
void sl_fx_params(int16_t *v, int32_t lat)
{
    int32_t p[FXP_N];
    uint32_t i;
    fx_dsp_params(p, lat);
    for (i = 0; i < FXP_N; i++)
        v[i] = (int16_t)clamp(p[i], -32768, 32767);
}

/* ---- samples */
uint32_t sl_samples_len(void) { return SMP_DATA_LEN; }
void sl_samples_set(const uint8_t *data) { SMP_DATA = data; }
uint32_t sl_pcm_len(void) { return smp_pcm_len(); }
void sl_pcm_build(void *buf) { smp_pcm_build((int16_t *)buf); }
void sl_grain_cap(uint32_t q16) { gr_lcap = q16 < (1u << 16) ? 1u << 16 : q16 > GR_LOAD_MAX ? GR_LOAD_MAX : q16; }
uint32_t sl_grain_cap_get(void) { return gr_lcap; }
uint32_t sl_grain_cap_max(void) { return GR_LOAD_MAX; }
