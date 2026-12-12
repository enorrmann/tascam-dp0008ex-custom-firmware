/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the sections (project.c), after core/project_core.c */

/* ---- projects (project.c project_apply / section_store / section_load): the sections A..D in proj_slot[], the
 * card keeps them (ui/files.c) */
static uint8_t sec_dirty;                    /* sections changed since the card last had them */
static void proj_foreign_parts(const project_t *p)
{
    uint32_t k;
    for (k = 0; k < NPART; k++)
        if (p->t[k].preset != 0xFFu && p->t[k].engine >= NENGINES) {
            set_engine_of(&trk[k], TRK_DEF[k][0]);
            apply_preset_to(&trk[k], TRK_DEF[k][1]);
        }
}
static void project_apply(const project_t *p)
{
    uint32_t k;
    transport_req = 2;
    panic_req = (1u << NTRK) - 1u;
    drum_mute = 0;
    for (k = 0; k < NTRK; k++)
        ex_off[k] = 0;
    fm1_irq_off();
    proj_apply(p, 1);
    song.sel = (uint8_t)(p->sel < NTRK ? p->sel : 0u);
    fm1_irq_on();
    for (k = 0; k < NPART; k++)
        if (p->t[k].preset == 0xFFu) {
            apply_preset_to(&trk[k], TRK_DEF[k][1]);
            steps_clear(&trk[k]);
        }
    proj_foreign_parts(p);
    sync_reload = 1;
    sl_force = 1;
}
static void section_store(uint32_t s)
{
    s &= 3u;
    fm1_irq_off();
    proj_capture(&proj_slot[s]);
    live_sec = (int8_t)s;
    fm1_irq_on();
    sec_dirty |= (uint8_t)(1u << s);
}
static int section_load(uint32_t s)          /* 0: an empty section */
{
    s &= 3u;
    if (!proj_ok(&proj_slot[s]))
        return 0;
    project_apply(&proj_slot[s]);
    live_sec = (int8_t)s;
    return 1;
}
