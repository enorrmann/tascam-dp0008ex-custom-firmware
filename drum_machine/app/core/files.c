/* Kit, pattern and project files (see files.h). */
#include <stdio.h>
#include <string.h>
#include "files.h"
#include "ini.h"
#include "smplib.h"
#include "dmio.h"
#include "engine.h"
#include "wavetable.h"
#include "freeze.h"

static const char *const modes[PM_COUNT] = { "oneshot", "gate", "loop", "wave", "grain" };
static const char *const emodes[EM_COUNT] = { "adsr", "adr", "cyclic" };
static const char *const ftypes[FT_COUNT] = { "off", "lpf", "bpf", "hpf", "peak", "ladder", "acid", "warm",
                                               "scream" };
static const char *const apans[AP_COUNT] = { "off", "alt", "swing", "rnd" };
const char *mode_name(int m) { return m >= 0 && m < PM_COUNT ? modes[m] : "?"; }
const char *env_mode_name(int m) { return m >= 0 && m < EM_COUNT ? emodes[m] : "?"; }
const char *filter_name(int m) { return m >= 0 && m < FT_COUNT ? ftypes[m] : "?"; }
const char *autopan_name(int m) { return m >= 0 && m < AP_COUNT ? apans[m] : "?"; }

static int name_index(const char *const *t, int n, const char *v, int def)
{
    int i;
    for (i = 0; i < n; i++) if (!strcmp(v, t[i])) return i;
    return def;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int two_ints(const char *v, int *a, int *b)
{
    const char *q = ini_next_int(v, a);
    if (!q || !ini_next_int(q, b)) return 0;
    if (*a < 0) *a = 0;
    if (*b < 0) *b = 0;
    return 1;
}

/* ---------------------------------------------------------------- */
/* kits
 *
 * One flat list, a section per sample that has a file:
 *   [kit]       format = dmkit 2, name, size (samples, multiple of 8)
 *   [sample N]  file, vol pan tune fine attack decay sustain release
 *               velsens choke mode reverse, amp_env, wt_size wt_pos env_pos,
 *               wt_xfade wt_frames wt_mip, filter (off lpf bpf hpf peak) cutoff
 *               reso env_flt flt_key flt_vel, env_mode (adsr adr cyclic),
 *               flt_mode flt_attack flt_decay flt_sustain flt_release (filter
 *               envelope; missing = a copy of the amplitude envelope),
 *               pe_mode pe_attack pe_decay pe_sustain pe_release pe_depth pe_vel,
 *               detune autopan (off alt swing rnd) lvl_jit chop,
 *               g_pos g_speed g_spread g_dens g_shape g_size g_rev g_jit g_keyf
 *               g_start (cold hot), freeze fz_len, unison (0 off, 2..10)
 *               uni_detune,
 *               region = a b, loop = a b */
static const char *const rk_names[RK_COUNT] = { "rev", "dly", "both", "cut" };   /* kit key rev_knob */

static void write_params(dmfile *f, const struct sound_params *p)
{
    dmf_printf(f, "vol = %d\r\npan = %d\r\ntune = %d\r\nfine = %d\r\n", p->vol, p->pan, p->tune, p->fine);
    dmf_printf(f, "attack = %d\r\ndecay = %d\r\nsustain = %d\r\nrelease = %d\r\n",
               p->attack, p->decay, p->sustain, p->release);
    dmf_printf(f, "velsens = %d\r\nchoke = %d\r\nmode = %s\r\nreverse = %d\r\n",
               p->vel_sens, p->choke, mode_name(p->mode), p->reverse);
    dmf_printf(f, "amp_env = %d\r\n", p->amp_env);
    dmf_printf(f, "wt_size = %d\r\nwt_pos = %d\r\nenv_pos = %d\r\n", p->wt_size, p->wt_pos, p->env_pos);
    dmf_printf(f, "wt_xfade = %d\r\nwt_frames = %d\r\nwt_mip = %d\r\n", p->wt_xfade, p->wt_frames, p->wt_mip);
    dmf_printf(f, "filter = %s\r\ncutoff = %d\r\nreso = %d\r\nenv_flt = %d\r\n",
               filter_name(p->filter), p->cutoff, p->reso, p->env_flt);
    dmf_printf(f, "flt_key = %d\r\nflt_vel = %d\r\nenv_mode = %s\r\n", p->flt_key, p->flt_vel, env_mode_name(p->env_mode));
    dmf_printf(f, "flt_mode = %s\r\nflt_attack = %d\r\nflt_decay = %d\r\nflt_sustain = %d\r\nflt_release = %d\r\n",
               env_mode_name(p->f_mode), p->f_attack, p->f_decay, p->f_sustain, p->f_release);
    dmf_printf(f, "pe_mode = %s\r\npe_attack = %d\r\npe_decay = %d\r\npe_sustain = %d\r\npe_release = %d\r\n",
               env_mode_name(p->pe_mode), p->pe_attack, p->pe_decay, p->pe_sustain, p->pe_release);
    dmf_printf(f, "pe_depth = %d\r\npe_vel = %d\r\n", p->pe_depth, p->pe_vel);
    dmf_printf(f, "detune = %d\r\nautopan = %s\r\nlvl_jit = %d\r\nchop = %d\r\n",
               p->detune, autopan_name(p->auto_pan), p->lvl_jit, p->chop);
    dmf_printf(f, "g_pos = %d\r\ng_speed = %d\r\ng_spread = %d\r\ng_dens = %d\r\ng_shape = %d\r\n",
               p->g_pos, p->g_speed, p->g_spread, p->g_dens, p->g_shape);
    dmf_printf(f, "g_size = %d\r\ng_rev = %d\r\ng_jit = %d\r\ng_keyf = %d\r\ng_start = %s\r\n",
               p->g_size, p->g_rev, p->g_jit, p->g_keyf, p->g_hot ? "hot" : "cold");
    dmf_printf(f, "freeze = %d\r\nfz_len = %d\r\n", p->freeze, p->fz_len);
    dmf_printf(f, "send = %d\r\ndsend = %d\r\n", p->send, p->send2);
    if (p->rev_knob) dmf_printf(f, "rev_knob = %s\r\n", rk_names[p->rev_knob % RK_COUNT]);
    dmf_printf(f, "unison = %d\r\nuni_detune = %d\r\n", p->unison, p->uni_detune);
}

int kit_save(const char *path, const struct kit *k)
{
    int i;
    dmfile *f = dmf_open(path, DMF_WRITE);
    if (!f) return -1;
    dmf_printf(f, "; drum machine kit - sample files are relative to the project folder\r\n");
    dmf_printf(f, "; one section per sample: [sample N], N = 1..size (bank = (N-1)/8 + 1)\r\n");
    dmf_printf(f, "[kit]\r\nformat = dmkit 2\r\nname = %s\r\nsize = %d\r\n", k->name, k->size);
    for (i = 0; i < DM_KIT_CAP; i++) {
        const struct kit_slot *s = &k->s[i];
        if (!s->file[0]) continue;
        dmf_printf(f, "\r\n[sample %d]\r\nfile = %s\r\n", i + 1, s->file);
        if (s->stream <= 1)
            dmf_printf(f, "stream = %d\r\n", s->stream);
        write_params(f, &s->p);
        if (s->start || s->end)
            dmf_printf(f, "region = %u %u\r\n", (unsigned)s->start, (unsigned)s->end);
        if (s->loop_start || s->loop_end)
            dmf_printf(f, "loop = %u %u\r\n", (unsigned)s->loop_start, (unsigned)s->loop_end);
    }
    dmf_close(f);
    return 0;
}

/* returns 1 if key was a sound parameter */
static int param_key(struct sound_params *p, const char *key, const char *v)
{
    int a;
    if (!strcmp(key, "vol"))          p->vol = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pan"))     p->pan = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "tune"))    p->tune = (int8_t)clampi(ini_int(v), -24, 24);
    else if (!strcmp(key, "fine"))    p->fine = (int8_t)clampi(ini_int(v), -50, 50);
    else if (!strcmp(key, "attack"))  p->attack = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "decay"))   p->decay = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "sustain")) p->sustain = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "release")) p->release = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "velsens")) p->vel_sens = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "choke"))   p->choke = (uint8_t)clampi(ini_int(v), 0, 8);
    else if (!strcmp(key, "reverse")) p->reverse = ini_int(v) != 0;
    else if (!strcmp(key, "wt_size")) p->wt_size = (uint8_t)clampi(ini_int(v), 0, WT_SIZES - 1);
    else if (!strcmp(key, "wt_pos"))  p->wt_pos = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "env_pos")) p->env_pos = (int8_t)clampi(ini_int(v), -127, 127);
    else if (!strcmp(key, "amp_env")) p->amp_env = (int8_t)clampi(ini_int(v), -127, 127);
    else if (!strcmp(key, "wt_xfade")) p->wt_xfade = ini_int(v) != 0;
    else if (!strcmp(key, "wt_frames")) p->wt_frames = (uint8_t)clampi(ini_int(v), 0, 3);
    else if (!strcmp(key, "wt_mip"))  p->wt_mip = ini_int(v) != 0;
    else if (!strcmp(key, "filter"))  p->filter = (uint8_t)name_index(ftypes, FT_COUNT, v, FT_OFF);
    else if (!strcmp(key, "cutoff"))  p->cutoff = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "reso"))    p->reso = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "env_flt")) p->env_flt = (int8_t)clampi(ini_int(v), -127, 127);
    else if (!strcmp(key, "flt_key")) p->flt_key = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "flt_vel")) p->flt_vel = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "env_mode")) p->env_mode = (uint8_t)name_index(emodes, EM_COUNT, v, EM_ADSR);
    else if (!strcmp(key, "pe_mode")) p->pe_mode = (uint8_t)name_index(emodes, EM_COUNT, v, EM_ADSR);
    else if (!strcmp(key, "flt_mode")) p->f_mode = (uint8_t)name_index(emodes, EM_COUNT, v, EM_ADSR);
    else if (!strcmp(key, "flt_attack")) p->f_attack = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "flt_decay")) p->f_decay = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "flt_sustain")) p->f_sustain = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "flt_release")) p->f_release = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pe_attack")) p->pe_attack = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pe_decay")) p->pe_decay = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pe_sustain")) p->pe_sustain = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pe_release")) p->pe_release = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "pe_depth")) p->pe_depth = (int8_t)clampi(ini_int(v), -48, 48);
    else if (!strcmp(key, "pe_vel"))  p->pe_vel = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "detune"))  p->detune = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "autopan")) p->auto_pan = (uint8_t)name_index(apans, AP_COUNT, v, AP_OFF);
    else if (!strcmp(key, "lvl_jit")) p->lvl_jit = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "chop")) {
        a = clampi(ini_int(v), 0, CHOP_MAX);
        p->chop = (uint8_t)(a < 2 ? 0 : a);
    }
    else if (!strcmp(key, "g_pos"))   p->g_pos = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "g_speed")) p->g_speed = (int8_t)clampi(ini_int(v), -80, 80);
    else if (!strcmp(key, "g_spread")) p->g_spread = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "g_dens"))  p->g_dens = (uint8_t)clampi(ini_int(v), 1, 16);
    else if (!strcmp(key, "g_shape")) p->g_shape = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "g_size"))  p->g_size = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "g_rev"))   p->g_rev = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "g_jit"))   p->g_jit = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "g_keyf"))  p->g_keyf = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "g_start")) p->g_hot = !strcmp(v, "hot");
    else if (!strcmp(key, "freeze"))  p->freeze = ini_int(v) != 0;
    else if (!strcmp(key, "fz_len"))  p->fz_len = (uint8_t)clampi(ini_int(v), 1, FZ_LEN_MAX);
    else if (!strcmp(key, "send"))    p->send = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "dsend"))   p->send2 = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "unison")) {
        a = clampi(ini_int(v), 0, UNI_MAX);
        p->unison = (uint8_t)(a < 2 ? 0 : a);
    }
    else if (!strcmp(key, "uni_detune")) p->uni_detune = (uint8_t)clampi(ini_int(v), 0, 100);
    else if (!strcmp(key, "rev_knob")) {
        for (a = 0; a < RK_COUNT; a++) if (!strcmp(v, rk_names[a])) p->rev_knob = (uint8_t)a;
    }
    else if (!strcmp(key, "mode")) {
        for (a = 0; a < PM_COUNT; a++) if (!strcmp(v, modes[a])) p->mode = (uint8_t)a;
    } else return 0;
    return 1;
}

struct kit_ctx {
    struct kit *k;
    int max_used;                         /* highest sample index with a file */
    uint8_t fenv[DM_KIT_CAP];             /* the section had a filter envelope key */
};

static void kit_key(void *ctx, const char *sect, const char *key, const char *v)
{
    struct kit_ctx *c = (struct kit_ctx *)ctx;
    struct kit *k = c->k;
    int a, b, i;
    if (!strcmp(sect, "kit")) {
        if (!strcmp(key, "name")) dm_strlcpy(k->name, v, sizeof k->name);
        else if (!strcmp(key, "size")) k->size = (uint8_t)((clampi(ini_int(v), DM_PADS, DM_KIT_CAP) + DM_PADS - 1) / DM_PADS * DM_PADS);
        return;
    }
    if (!strncmp(sect, "sample", 6)) {
        struct kit_slot *s;
        i = ini_int(sect + 6) - 1;
        if (i < 0 || i >= DM_KIT_CAP) return;
        s = &k->s[i];
        if (!strcmp(key, "file")) {
            dm_strlcpy(s->file, v, sizeof s->file);
            if (v[0] && i > c->max_used) c->max_used = i;
        } else if (!strcmp(key, "stream")) {
            s->stream = ini_int(v) != 0;
        } else if (!strcmp(key, "region") && two_ints(v, &a, &b)) {
            s->start = (uint32_t)a; s->end = (uint32_t)b;
        } else if (!strcmp(key, "loop") && two_ints(v, &a, &b)) {
            s->loop_start = (uint32_t)a; s->loop_end = (uint32_t)b;
        } else {
            if (!strncmp(key, "flt_", 4) && strcmp(key, "flt_key") && strcmp(key, "flt_vel")) c->fenv[i] = 1;
            param_key(&s->p, key, v);
        }
    }
}

int kit_load(const char *path, struct kit *k)
{
    static struct kit_ctx c;
    char name[DM_NAME_MAX];
    int r, need;
    dm_basename_noext(name, path, sizeof name);
    kit_defaults(k, name);
    memset(&c, 0, sizeof c);
    c.k = k;
    c.max_used = -1;
    r = ini_parse(path, kit_key, &c);
    for (need = 0; need < DM_KIT_CAP; need++) {   /* kit from before 1.5: the filter followed the amp envelope */
        struct sound_params *p = &k->s[need].p;
        if (c.fenv[need]) continue;
        p->f_mode = p->env_mode; p->f_attack = p->attack; p->f_decay = p->decay;
        p->f_sustain = p->sustain; p->f_release = p->release;
    }
    need = (c.max_used + DM_PADS) / DM_PADS * DM_PADS;   /* never hide a sample */
    if (need > k->size) k->size = (uint8_t)need;
    return r;
}

int kit_resolve(struct kit *k, const char *base, char *first_missing, int n)
{
    char path[DM_PATH_MAX];
    int i, missing = 0;
    for (i = 0; i < DM_KIT_CAP; i++) {
        struct kit_slot *s = &k->s[i];
        const char *err;
        if (!s->file[0] || s->smp) continue;
        snprintf(path, sizeof path, "%s/%s", base, s->file);
        if (s->stream > 1)                                              /* not in the file */
            s->stream = PM_RAM_ONLY(s->p.mode) ? 0 : (uint8_t)stream_by_size(path);
        s->smp = smp_get(path, s->stream, &err);
        if (!s->smp) {
            if (!missing && first_missing) dm_strlcpy(first_missing, s->file, (size_t)n);
            missing++;
        }
    }
    return missing;
}

void kit_release(struct kit *k)
{
    int i;
    for (i = 0; i < DM_KIT_CAP; i++) {
        struct sample *s = k->s[i].smp;
        struct wtable *t = k->s[i].wt;
        struct sample *z = k->s[i].fz;
        k->s[i].wt = 0;
        if (t) { engine_kill_table(t); wt_free(t); }
        k->s[i].fz = 0;
        fz_free(z);
        k->s[i].smp = 0;                  /* the engine stops looking first */
        smp_put(s, k->s[i].stream);
    }
}

/* ---------------------------------------------------------------- */
/* projects */
void project_dir(char *dst, size_t n, const char *project, const char *sub)
{
    if (sub)
        snprintf(dst, n, "%s/%s/%s", DM_PROJECTS, project, sub);
    else
        snprintf(dst, n, "%s/%s", DM_PROJECTS, project);
}

int project_save(const struct project *pr)
{
    char path[DM_PATH_MAX];
    dmfile *f;
    project_dir(path, sizeof path, pr->name, "project.ini");
    f = dmf_open(path, DMF_WRITE);
    if (!f) return -1;
    dmf_printf(f, "[project]\r\nformat = dmproj 1\r\nname = %s\r\n", pr->name);
    dmf_printf(f, "kit = %s\r\npattern = %s\r\nmaster = %d\r\n", pr->kit, pr->pattern, pr->master);
    dmf_printf(f, "; 1 = envelopes (attack/decay/sustain/release) on, 0 = off (full level, less CPU)\r\n");
    dmf_printf(f, "env = %d\r\n", pr->env);
    {   /* DSP effect (1.6): module name, rate divider, return level, parameters */
        int i;
        int k;
        dmf_printf(f, "; DSP effect: fx = module, fx_rate = 44100 / n, fx_return 0..127,\r\n");
        dmf_printf(f, "; fx_<module>_p<n> = parameter n of each module (kept when switching)\r\n");
        dmf_printf(f, "fx = %s\r\nfx_rate = %d\r\nfx_return = %d\r\n", pr->fx, pr->fx_rate, pr->fx_ret);
        for (k = 0; k < PROJ_FX_MOD; k++)
            for (i = 0; i < PROJ_FX_PAR; i++)
                if (pr->fxm[k].name[0] && (pr->fxm[k].set & (1ul << i)))
                    dmf_printf(f, "fx_%s_p%d = %d\r\n", pr->fxm[k].name, i, pr->fxm[k].par[i]);
    }
    dmf_close(f);
    return 0;
}

static void proj_key(void *ctx, const char *sect, const char *key, const char *v)
{
    struct project *pr = (struct project *)ctx;
    if (strcmp(sect, "project")) return;
    if (!strcmp(key, "kit"))     dm_strlcpy(pr->kit, v, sizeof pr->kit);
    else if (!strcmp(key, "pattern")) dm_strlcpy(pr->pattern, v, sizeof pr->pattern);
    else if (!strcmp(key, "master"))  pr->master = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strcmp(key, "env"))     pr->env = ini_int(v) != 0;
    else if (!strcmp(key, "fx"))      dm_strlcpy(pr->fx, v, sizeof pr->fx);
    else if (!strcmp(key, "fx_rate")) pr->fx_rate = (uint8_t)clampi(ini_int(v), 1, 4);
    else if (!strcmp(key, "fx_return")) pr->fx_ret = (uint8_t)clampi(ini_int(v), 0, 127);
    else if (!strncmp(key, "fx_", 3)) {   /* fx_<module>_p<n> */
        size_t l = strlen(key), d = 0;
        char name[12];
        struct proj_fx *e;
        int n = 0;
        while (d < 2 && l > d && key[l - 1 - d] >= '0' && key[l - 1 - d] <= '9') d++;   /* 1 or 2 digits */
        if (!d || l < 6 + d || key[l - d - 1] != 'p' || key[l - d - 2] != '_') return;
        n = key[l - d] - '0';
        if (d == 2) n = n * 10 + key[l - 1] - '0';
        if (n >= PROJ_FX_PAR || l - d - 5 >= sizeof name) return;
        memcpy(name, key + 3, l - d - 5);
        name[l - d - 5] = 0;
        e = project_fx(pr, name, 1);
        if (!e) return;
        e->par[n] = (int16_t)clampi(ini_int(v), -32768, 32767);
        e->set |= 1ul << n;
    }
}

struct proj_fx *project_fx(struct project *pr, const char *name, int create)
{
    int k;
    for (k = 0; k < PROJ_FX_MOD; k++)
        if (pr->fxm[k].name[0] && !strcmp(pr->fxm[k].name, name)) return &pr->fxm[k];
    if (!create) return 0;
    for (k = 0; k < PROJ_FX_MOD; k++)
        if (!pr->fxm[k].name[0]) {
            memset(&pr->fxm[k], 0, sizeof pr->fxm[k]);
            dm_strlcpy(pr->fxm[k].name, name, sizeof pr->fxm[k].name);
            return &pr->fxm[k];
        }
    return 0;
}

int project_load(const char *name, struct project *pr)
{
    char path[DM_PATH_MAX];
    memset(pr, 0, sizeof *pr);
    dm_strlcpy(pr->name, name, sizeof pr->name);
    pr->master = 100;
    strcpy(pr->fx, "reverb");
    pr->fx_rate = 1;
    pr->fx_ret = 100;
    strcpy(pr->kit, "Kit 1");
    strcpy(pr->pattern, "Patron 1");
    project_dir(path, sizeof path, name, "project.ini");
    return ini_parse(path, proj_key, pr);
}

int project_create(const char *name)
{
    char path[DM_PATH_MAX];
    struct project pr;
    dm_mkdir(DM_ROOT);
    dm_mkdir(DM_PROJECTS);
    dm_mkdir(DM_LIB_ROOT);
    project_dir(path, sizeof path, name, 0);
    if (dm_mkdir(path)) return -1;
    project_dir(path, sizeof path, name, "KITS");
    dm_mkdir(path);
    project_dir(path, sizeof path, name, "PATTERNS");
    dm_mkdir(path);
    project_dir(path, sizeof path, name, "SONGS");
    dm_mkdir(path);
    project_dir(path, sizeof path, name, "SAMPLES");
    dm_mkdir(path);
    project_dir(path, sizeof path, name, "project.ini");
    if (dm_exists(path)) return 0;
    project_load(name, &pr);
    return project_save(&pr);
}

int project_plan_sample(const char *project, const char *src, char *rel, size_t n, int *copy,
                        int (*taken)(const char *rel))
{
    char dir[DM_PATH_MAX], dst[DM_PATH_MAX + 140], stem[128], cand[140], crel[150];
    const char *base = strrchr(src, '/'), *ext;
    uint32_t ssize, sstamp, dsize, dstamp;
    size_t l;
    int k;
    *copy = 0;
    project_dir(dir, sizeof dir, project, 0);
    l = strlen(dir);
    if (!strncmp(src, dir, l) && src[l] == '/') {          /* already in the project */
        dm_strlcpy(rel, src + l + 1, n);
        return 0;
    }
    if (dm_stat(src, &ssize, &sstamp)) return -1;
    ssize = dm_import_size(src);                           /* converted to 16-bit: its size */
    base = base ? base + 1 : src;
    ext = strrchr(base, '.');
    if (!ext) ext = base + strlen(base);
    l = (size_t)(ext - base);
    if (l >= sizeof stem) l = sizeof stem - 1;
    memcpy(stem, base, l);
    stem[l] = 0;
    project_dir(dir, sizeof dir, project, "SAMPLES");
    dm_mkdir(dir);
    for (k = 1; k < 1000; k++) {
        if (k == 1) snprintf(cand, sizeof cand, "%s%s", stem, ext);
        else snprintf(cand, sizeof cand, "%s-%d%s", stem, k, ext);
        snprintf(crel, sizeof crel, "SAMPLES/%s", cand);
        if (strlen(crel) >= n) return -1;
        if (taken && taken(crel)) continue;               /* a copy on its way there */
        snprintf(dst, sizeof dst, "%s/%s", dir, cand);
        if (!dm_stat(dst, &dsize, &dstamp)) {
            if (dsize != ssize) continue;                  /* another sample with that name */
        } else {
            *copy = 1;
        }
        dm_strlcpy(rel, crel, n);
        return 0;
    }
    return -1;
}

int project_import_sample(const char *project, const char *src, char *rel, size_t n)
{
    char dst[DM_PATH_MAX];
    int copy;
    if (project_plan_sample(project, src, rel, n, &copy, 0)) return -1;
    if (!copy) return 0;
    project_dir(dst, sizeof dst, project, rel);
    return dm_import_into(src, dst, 1, 0);
}

static int same_ci(const char *x, const char *y)
{
    for (; *x && *y; x++, y++)
        if ((*x | 32) != (*y | 32)) return 0;
    return *x == *y;
}

static int kit_uses(const struct kit *k, const char *rel)
{
    int i;
    for (i = 0; i < DM_KIT_CAP; i++)
        if (k->s[i].file[0] && same_ci(k->s[i].file, rel)) return 1;
    return 0;
}

/* used by k or by any kit file of the project */
static int sample_used(const char *project, const struct kit *k, const char *rel)
{
    static struct kit tmp;
    char dir[DM_PATH_MAX], path[DM_PATH_MAX + 72];
    dmdir *d;
    dm_dirent de;
    int used = 0;
    if (k && kit_uses(k, rel)) return 1;
    project_dir(dir, sizeof dir, project, "KITS");
    d = dmd_open(dir);
    if (!d) return 0;
    while (!used && dmd_read(d, &de)) {
        const char *x = strrchr(de.name, '.');
        if (de.dir || !x || !same_ci(x, KIT_EXT)) continue;
        snprintf(path, sizeof path, "%s/%s", dir, de.name);
        if (kit_load(path, &tmp) == 0) used = kit_uses(&tmp, rel);
    }
    dmd_close(d);
    return used;
}

int project_unused_samples(const char *project, const struct kit *k, int del, uint32_t *bytes)
{
    char dir[DM_PATH_MAX], rel[DM_PATH_MAX], path[DM_PATH_MAX + 260];
    dmdir *d;
    dm_dirent de;
    int n = 0, found;
    *bytes = 0;
    project_dir(dir, sizeof dir, project, "SAMPLES");
    if (!del) {
        d = dmd_open(dir);
        if (!d) return 0;
        while (dmd_read(d, &de)) {
            if (de.dir) continue;
            snprintf(rel, sizeof rel, "SAMPLES/%s", de.name);
            if (!sample_used(project, k, rel)) { n++; *bytes += de.size; }
        }
        dmd_close(d);
        return n;
    }
    do {                          /* delete one at a time: never while listing */
        found = 0;
        d = dmd_open(dir);
        if (!d) break;
        while (dmd_read(d, &de)) {
            if (de.dir) continue;
            snprintf(rel, sizeof rel, "SAMPLES/%s", de.name);
            if (!sample_used(project, k, rel)) { found = 1; break; }
        }
        dmd_close(d);
        if (found) {
            snprintf(path, sizeof path, "%s/%s", dir, de.name);
            if (dm_remove(path)) return -1;
            n++;
            *bytes += de.size;
        }
    } while (found);
    return n;
}

int project_copy(const char *from, const char *to)
{
    char a[DM_PATH_MAX], b[DM_PATH_MAX];
    struct project pr;
    project_dir(a, sizeof a, from, 0);
    project_dir(b, sizeof b, to, 0);
    if (dm_exists(b)) return -1;
    if (dm_copy_tree(a, b)) return -1;
    project_load(to, &pr);                 /* the name inside project.ini */
    return project_save(&pr);
}

int project_rename(const char *from, const char *to)
{
    char a[DM_PATH_MAX], b[DM_PATH_MAX];
    struct project pr;
    project_dir(a, sizeof a, from, 0);
    project_dir(b, sizeof b, to, 0);
    if (dm_exists(b) || dm_rename(a, b)) return -1;
    project_load(to, &pr);
    return project_save(&pr);
}

int project_remove(const char *name)
{
    char a[DM_PATH_MAX];
    if (!name[0]) return -1;
    project_dir(a, sizeof a, name, 0);
    return dm_remove_tree(a);
}

/* drums.ini: the last project, the RAM / stream limit, import, polyphony */
int dm_ram_limit_kb = SMP_RAM_MAX_DEF;
int dm_poly = DM_DEF_POLY;
static char last_name[DM_NAME_MAX];

static void last_key(void *ctx, const char *sect, const char *key, const char *v)
{
    if (!strcmp(key, "project")) dm_strlcpy((char *)ctx, v, DM_NAME_MAX);
    else if (!strcmp(key, "ram_limit_kb")) dm_ram_limit_kb = clampi(ini_int(v), 0, 8192);
    else if (!strcmp(key, "import_16bit")) dm_import_16 = clampi(ini_int(v), 0, 2);
    else if (!strcmp(key, "polyphony")) dm_poly = clampi(ini_int(v), 1, DM_MAX_POLY);
}

int last_project(char *name, size_t n)
{
    char b[DM_NAME_MAX] = "";
    ini_parse(DM_SETTINGS, last_key, b);
    dm_strlcpy(last_name, b, sizeof last_name);
    if (!b[0]) return -1;
    dm_strlcpy(name, b, n);
    return 0;
}

static void settings_save(void)
{
    dmfile *f;
    dm_mkdir(DM_ROOT);
    f = dmf_open(DM_SETTINGS, DMF_WRITE);
    if (!f) return;
    dmf_printf(f, "; drum machine settings\r\n[drums]\r\nproject = %s\r\n", last_name);
    dmf_printf(f, "; samples up to this size (KB in RAM) load whole, bigger ones stream\r\n");
    dmf_printf(f, "ram_limit_kb = %d\r\n", dm_ram_limit_kb);
    dmf_printf(f, "; samples added to a project: 0 copied as they are, 1 stored as 16-bit,\r\n; 2 stored as 16-bit mono ((L+R)/2); 24/32-bit and float are dithered\r\n");
    dmf_printf(f, "import_16bit = %d\r\n", dm_import_16);
    dmf_printf(f, "; voices sounding at once (1..%d; the CPU guard may cut below it)\r\n", DM_MAX_POLY);
    dmf_printf(f, "polyphony = %d\r\n", dm_poly);
    dmf_close(f);
}

void set_last_project(const char *name)
{
    dm_strlcpy(last_name, name, sizeof last_name);
    settings_save();
}

void set_import_16(int on)
{
    dm_import_16 = clampi(on, 0, 2);
    settings_save();
}

void set_poly(int n)
{
    dm_poly = clampi(n, 1, DM_MAX_POLY);
    settings_save();
}

void set_ram_limit(int kb)
{
    dm_ram_limit_kb = clampi(kb, 0, 8192);
    settings_save();
}

int stream_by_size(const char *path)
{
    return smp_ram_bytes(path) > (uint32_t)dm_ram_limit_kb * 1024;
}

/* ---------------------------------------------------------------- */
/* folders */
static int dm_same_ci(const char *x, const char *y)
{
    for (; *x && *y; x++, y++)
        if ((*x | 32) != (*y | 32)) return 0;
    return *x == *y;
}

static int ci_less(const char *x, const char *y)
{
    for (; *x && *y; x++, y++) {
        int p = *x | 32, q = *y | 32;
        if (p != q) return p < q;
    }
    return *x < *y;
}

int dm_list(const char *dir, const char *ext, char (*names)[DM_NAME_MAX], int max)
{
    dmdir *d = dmd_open(dir);
    dm_dirent de;
    int n = 0, i, j;
    char tmp[DM_NAME_MAX];
    if (!d) return 0;
    while (n < max && dmd_read(d, &de)) {
        if (ext) {
            const char *x = strrchr(de.name, '.');
            if (de.dir || !x || !dm_same_ci(x, ext)) continue;
            if ((size_t)(x - de.name) >= DM_NAME_MAX) continue;
            dm_basename_noext(names[n], de.name, DM_NAME_MAX);
        } else {
            if (!de.dir || strlen(de.name) >= DM_NAME_MAX) continue;
            strcpy(names[n], de.name);
        }
        n++;
    }
    dmd_close(d);
    for (i = 1; i < n; i++) {                       /* insertion sort */
        strcpy(tmp, names[i]);
        for (j = i; j > 0 && ci_less(tmp, names[j - 1]); j--) strcpy(names[j], names[j - 1]);
        strcpy(names[j], tmp);
    }
    return n;
}

static int copy_data(const char *from, const char *to, int show, volatile uint32_t *done_out)
{
    static uint8_t buf_ui[32768], buf_bg[32768];  /* one per task that may copy */
    uint8_t *buf = show ? buf_ui : buf_bg;
    dmfile *a = dmf_open(from, DMF_READ), *b;
    int n, r = 0;
    uint32_t done = 0, total;
    const char *name = strrchr(from, '/');
    char what[40];
    if (!a) return -1;
    b = dmf_open(to, DMF_WRITE);
    if (!b) { dmf_close(a); return -1; }
    total = dmf_size(a);
    dmf_expand(b, total);                         /* one contiguous run on the card */
    name = name ? name + 1 : from;
    snprintf(what, sizeof what, "copy %s", name);
    while ((n = dmf_read(a, buf, sizeof buf_ui)) > 0) {
        if (dmf_write(b, buf, (uint32_t)n) != n) { r = -1; break; }
        done += (uint32_t)n;
        if (done_out) *done_out = done;
        if (show && total > 65536) dm_progress(what, done, total);
    }
    if (n < 0) r = -1;
    dmf_close(a);
    dmf_close(b);
    return r;
}

int dm_copy_file(const char *from, const char *to)
{
    return copy_data(from, to, 1, 0);
}

int dm_copy_into(const char *from, const char *to, int show, volatile uint32_t *done)
{
    char part[DM_PATH_MAX + 8];
    snprintf(part, sizeof part, "%s.part", to);
    dm_remove(part);
    if (copy_data(from, part, show, done) || dm_rename(part, to)) {
        dm_remove(part);
        return -1;
    }
    return 0;
}

int dm_copy_tree(const char *from, const char *to)
{
    char a[DM_PATH_MAX + 64], b[DM_PATH_MAX + 64];
    dmdir *d;
    dm_dirent de;
    int r = 0;
    if (dm_mkdir(to)) return -1;
    d = dmd_open(from);
    if (!d) return -1;
    while (!r && dmd_read(d, &de)) {
        snprintf(a, sizeof a, "%s/%s", from, de.name);
        snprintf(b, sizeof b, "%s/%s", to, de.name);
        r = de.dir ? dm_copy_tree(a, b) : dm_copy_file(a, b);
    }
    dmd_close(d);
    return r;
}

int dm_remove_tree(const char *path)
{
    char p[DM_PATH_MAX + 64];
    dm_dirent de;
    for (;;) {                       /* first entry each time: never delete while listing */
        dmdir *d = dmd_open(path);
        int got;
        if (!d) break;
        got = dmd_read(d, &de);
        dmd_close(d);
        if (!got) break;
        snprintf(p, sizeof p, "%s/%s", path, de.name);
        if (de.dir ? dm_remove_tree(p) : dm_remove(p)) return -1;
    }
    return dm_remove(path);
}
