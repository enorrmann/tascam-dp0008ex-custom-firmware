/*
 * Kit and project files (plain text, INI style).  A project keeps copies
 * of its samples in its own SAMPLES folder and its kit names them by path
 * relative to the project folder ("SAMPLES/kick.wav"), so the project does
 * not depend on files elsewhere on the card.  Patterns (patfile.h) name
 * samples by their position in the kit.
 */
#ifndef FILES_H
#define FILES_H

#include "dm.h"

#define DM_PROJECTS   "/DRUMS/PROJECTS"
#define DM_EXPORT     "/DRUMS/EXPORT"
#define DM_SETTINGS   "/DRUMS/drums.ini"     /* project = last opened project */
#define KIT_EXT       ".kit"

#define PROJ_FX_PAR 32
#define PROJ_FX_MOD 8
struct proj_fx {                     /* one effect's parameters (kept when switching effects) */
    char     name[12];               /* "" = unused */
    uint32_t set;                    /* bit i = par[i] saved (else the module default) */
    int16_t  par[PROJ_FX_PAR];
};
struct project {
    char     name[DM_NAME_MAX];
    char     kit[DM_NAME_MAX];       /* current kit (file name without .kit) */
    char     pattern[DM_NAME_MAX];   /* current pattern */
    uint8_t  master;
    uint8_t  env;                    /* 1 = sample envelopes (ADSR) on; default 0 = off */
    /* DSP effect (send / return): module name, rate divider 1..4, return level */
    char     fx[12];
    uint8_t  fx_rate, fx_ret;
    struct proj_fx fxm[PROJ_FX_MOD];
};
struct proj_fx *project_fx(struct project *pr, const char *name, int create);   /* 0 = none / full */

int  kit_save(const char *path, const struct kit *k);
int  kit_load(const char *path, struct kit *k);         /* files only, no samples */
/* load the samples of every slot, files relative to base (the project
 * folder); returns the number of missing files */
int  kit_resolve(struct kit *k, const char *base, char *first_missing, int n);
void kit_release(struct kit *k);                         /* drop the sample references */


int  project_save(const struct project *pr);
int  project_load(const char *name, struct project *pr);
void project_dir(char *dst, size_t n, const char *project, const char *sub);  /* sub may be NULL */
int  project_create(const char *name);                   /* folders + project.ini */
/* bring a WAV into the project's SAMPLES folder: copied unless a file with
 * the same name and size is there already (then that one is used); a
 * different file with the same name gets "name-2.wav" ...  A file already
 * inside the project folder is used where it is.  rel = path relative to
 * the project folder.  0 = ok */
int  project_import_sample(const char *project, const char *src, char *rel, size_t n);
/* the same decision without copying: rel = where src belongs, *copy = 1 if
 * it still has to be copied there (to project_dir(project, rel)).  taken
 * (may be NULL) = names already promised to copies in progress. */
int  project_plan_sample(const char *project, const char *src, char *rel, size_t n, int *copy,
                         int (*taken)(const char *rel));
/* files in the project's SAMPLES folder that no kit uses (k = the kit in
 * memory, plus every kit file in KITS).  del = 1 deletes them.  Returns how
 * many, *bytes their total size; -1 on error */
int  project_unused_samples(const char *project, const struct kit *k, int del, uint32_t *bytes);
int  project_copy(const char *from, const char *to);     /* whole folder, 0 = ok */
int  project_rename(const char *from, const char *to);
int  project_remove(const char *name);                   /* whole folder */
int  last_project(char *name, size_t n);                 /* from DM_SETTINGS, 0 = ok */
void set_last_project(const char *name);
/* RAM / stream limit (drums.ini ram_limit_kb): a sample that would take
 * more than this in RAM starts as streamed when it is put in the kit */
extern int dm_ram_limit_kb;
void set_ram_limit(int kb);
int  stream_by_size(const char *path);                   /* 1 = above the limit */
/* import as 16-bit (drums.ini import_16bit, wavconv.c): 0 off, 1 = new
 * samples that are not 16-bit PCM are written to the project as 16-bit
 * (TPDF dither), 2 = the same and stereo becomes mono */
extern int dm_import_16;
void set_import_16(int on);
extern int dm_poly;                        /* drums.ini polyphony (engine_set_poly) */
void set_poly(int n);
int  dm_import_into(const char *from, const char *to, int show, volatile uint32_t *done);   /* copy or convert */
uint32_t dm_import_size(const char *src);                /* size of the project copy of src */
int  dm_import_needed(const char *path, uint32_t *rate); /* 1 = would be converted; *rate = its rate */
extern uint32_t dm_conv_ms, dm_conv_io_ms;               /* last conversion: wall time, of it card I/O */
/* in place: convert (1), or rewrite a file in several runs on the card as
 * one contiguous run (2); 0 nothing to do, -1 error */
int  dm_reimport(const char *path, int show);
int16_t  dm_dither16(int32_t v24);                       /* 24-bit value -> 16, dithered */

/* names in a folder, sorted (case-insensitive): ext = ".pat" etc. lists
 * files with that extension (names without it), ext NULL lists folders.
 * Names longer than DM_NAME_MAX-1 are skipped.  Returns how many. */
int  dm_list(const char *dir, const char *ext, char (*names)[DM_NAME_MAX], int max);
int  dm_copy_file(const char *from, const char *to);   /* with progress on screen */
/* copy to "to.part", then rename to "to" (a half copy never has the real
 * name).  show = progress on screen (UI task only); done = bytes so far. */
int  dm_copy_into(const char *from, const char *to, int show, volatile uint32_t *done);
int  dm_copy_tree(const char *from, const char *to);
int  dm_remove_tree(const char *path);

const char *mode_name(int m);
const char *env_mode_name(int m);
const char *filter_name(int m);
const char *autopan_name(int m);

#endif
