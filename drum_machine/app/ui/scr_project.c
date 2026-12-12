/*
 * Project menu (MENU -> Project).  A project is a folder under
 * /DRUMS/PROJECTS with project.ini, its kit (KITS/, one for now) and its
 * patterns (PATTERNS/, as many as wanted); everything is plain text and
 * saved by itself (app.c).  The last opened project is in /DRUMS/drums.ini.
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "mempool.h"
#include "bgcopy.h"
#include "midifile.h"

#define LIST_MAX 256
static char names[LIST_MAX][DM_NAME_MAX];
static const char *ptrs[LIST_MAX];

/* name entry; trims the spaces at the ends, 1 = got a usable name */
int app_ask_name(const char *title, char *buf, size_t n)
{
    char *p, *e;
    if (!ui_text_input(title, buf, n)) return 0;
    for (p = buf; *p == ' '; p++) ;
    memmove(buf, p, strlen(p) + 1);
    for (e = buf + strlen(buf); e > buf && e[-1] == ' '; e--) e[-1] = 0;
    if (!buf[0]) { ui_message(title, "Name is empty", 0); return 0; }
    return 1;
}

/* pick a name from a list; -1 = none */
int app_pick(const char *title, const char *dir, const char *ext, const char *current, char *out)
{
    int n = dm_list(dir, ext, names, LIST_MAX), i, sel = 0;
    if (!n) { ui_message(title, "None found", 0); return -1; }
    for (i = 0; i < n; i++) {
        ptrs[i] = names[i];
        if (current && !strcmp(names[i], current)) sel = i;
    }
    i = ui_menu(title, ptrs, n, sel);
    if (i < 0) return -1;
    dm_strlcpy(out, names[i], DM_NAME_MAX);
    return i;
}

static int exists(const char *name)
{
    char p[DM_PATH_MAX];
    project_dir(p, sizeof p, name, 0);
    return dm_exists(p) != 0;
}

static void free_name(char *buf, const char *base)
{
    int i;
    for (i = 1; i < 1000; i++) {
        snprintf(buf, DM_NAME_MAX, "%s %d", base, i);
        if (!exists(buf)) return;
    }
}

/* MIDI track names: "NN sample"; 0 = not a kit sample (left out) */
static const char *midi_name(void *ctx, int inst)
{
    static char b[DM_NAME_MAX + 4];
    const struct kit_slot *ks;
    const char *n, *e;
    (void)ctx;
    if (inst < 1 || inst > A.kit.size) return 0;
    ks = &A.kit.s[inst - 1];
    if (!ks->file[0]) return 0;
    if (ks->smp) n = ks->smp->name, e = n + strlen(n);
    else {
        n = strrchr(ks->file, '/');
        n = n ? n + 1 : ks->file;
        e = strrchr(n, '.');
        if (!e) e = n + strlen(n);
    }
    snprintf(b, sizeof b, "%02d %.*s", inst, (int)(e - n), n);
    return b;
}

/* the current pattern -> <project>/MIDI/<pattern>.mid */
static void export_midi(void)
{
    char path[DM_PATH_MAX], l1[24], l2[24];
    int n, full;
    size_t k;
    project_dir(path, sizeof path, A.proj.name, "MIDI");
    if (dm_mkdir(path)) { ui_message("Export MIDI", "could not create", "the MIDI folder"); return; }
    k = strlen(path);
    snprintf(path + k, sizeof path - k, "/%s" MIDI_EXT, A.proj.pattern);
    gfx_clear();
    ui_title("Exporting MIDI...");
    lcd_flush();
    n = midi_export(path, tracker_song(), A.proj.pattern, midi_name, 0, &full);
    snprintf(l1, sizeof l1, "MIDI/%.12s" MIDI_EXT, A.proj.pattern);
    if (n == -2) ui_message("Export MIDI", "not enough memory", 0);
    else if (n < 0) ui_message("Export MIDI", "could not write", l1);
    else {
        snprintf(l2, sizeof l2, "%d note%s%s", n, n == 1 ? "" : "s", full ? " (too many)" : "");
        ui_message("MIDI exported", l1, l2);
    }
}

void project_menu(void)
{
    static const char *const items[] = {
        "Save", "Export MIDI", "Open project", "New project", "Duplicate project", "Rename project",
        "Delete project", "Kit size", "Clear kit", "Clear unused samples", "Memory",
        "RAM/stream limit", "FX (DSP)",
    };
    char t[24], name[DM_NAME_MAX];
    int sel;
    snprintf(t, sizeof t, "Proj: %s", A.proj.name);
    sel = ui_menu(t, items, sizeof items / sizeof items[0], 0);
    if (sel == 1) { bg_wait(); export_midi(); return; }
    if (sel > 1) sel--;                     /* the rest as numbered below */
    if (sel == 11) { fx_screen(); return; }
    if (sel >= 0 && sel != 6 && sel != 9 && sel != 10) bg_wait();      /* file operations: copies done first */
    if (sel == 0) {
        int err = app_save_all();
        char l[24];
        snprintf(l, sizeof l, "%.20s", A.proj.name);
        if (!err) ui_message("Saved", l, "kit and pattern ok");
        else ui_message("SAVE ERROR", err & 1 ? "kit" : err & 2 ? "pattern" : "project", l);
        return;
    }
    sel--;
    switch (sel) {
    case 0:
        app_save_now();
        if (app_pick("Open project", DM_PROJECTS, 0, A.proj.name, name) >= 0 &&
            strcmp(name, A.proj.name)) {
            app_close_project();
            app_open_project(name);
        }
        break;
    case 1:
        free_name(name, "Project");
        if (!app_ask_name("New project", name, sizeof name)) break;
        if (exists(name)) { ui_message("Already exists", name, 0); break; }
        app_close_project();
        app_open_project(name);
        break;
    case 2:
        app_save_now();
        snprintf(name, sizeof name, "%.18s copy", A.proj.name);
        if (!app_ask_name("Duplicate as", name, sizeof name)) break;
        if (exists(name)) { ui_message("Already exists", name, 0); break; }
        ui_title("Copying...");
        lcd_flush();
        if (project_copy(A.proj.name, name)) { ui_message("Error", "could not copy", name); break; }
        app_close_project();
        app_open_project(name);
        break;
    case 3:
        app_save_now();
        dm_strlcpy(name, A.proj.name, sizeof name);
        if (!app_ask_name("Rename project", name, sizeof name) || !strcmp(name, A.proj.name)) break;
        if (exists(name)) { ui_message("Already exists", name, 0); break; }
        if (project_rename(A.proj.name, name)) { ui_message("Error", "could not rename", 0); break; }
        {                                   /* loaded samples know their new path (streamed ones reopen by it) */
            char a[DM_PATH_MAX], b[DM_PATH_MAX];
            int i;
            for (i = 0; i < DM_KIT_CAP; i++) {
                if (!A.kit.s[i].file[0]) continue;
                project_dir(a, sizeof a, A.proj.name, A.kit.s[i].file);
                project_dir(b, sizeof b, name, A.kit.s[i].file);
                smp_rename(a, b);
            }
        }
        dm_strlcpy(A.proj.name, name, sizeof A.proj.name);
        set_last_project(name);
        break;
    case 4: {
        char l[24];
        if (app_pick("Delete project", DM_PROJECTS, 0, 0, name) < 0) break;
        if (!strcmp(name, A.proj.name)) {
            ui_message("It is open", "Open another project", "before deleting it");
            break;
        }
        snprintf(l, sizeof l, "%.20s", name);
        if (!ui_confirm("Delete project", l, "with kit and patterns?")) break;
        if (project_remove(name)) ui_message("Error", "could not delete", "everything");
        break;
    }
    case 5: {                               /* kit size: 8 .. DM_KIT_CAP, by banks */
        static char lab[DM_KIT_CAP / DM_PADS][24];
        static const char *opt[DM_KIT_CAP / DM_PADS];
        int n = DM_KIT_CAP / DM_PADS, i, cur = A.kit.size / DM_PADS - 1, last = -1;
        char l[24];
        for (i = 0; i < n; i++) {
            snprintf(lab[i], sizeof lab[i], "%3d (%d bank%s)%s", (i + 1) * DM_PADS, i + 1,
                     i ? "s" : "", i == cur ? " *" : "");
            opt[i] = lab[i];
        }
        snprintf(l, sizeof l, "Samples: %d", A.kit.size);
        i = ui_menu(l, opt, n, cur);
        if (i < 0 || i == cur) break;
        for (n = 0; n < DM_KIT_CAP; n++) if (A.kit.s[n].file[0]) last = n;
        if (last >= (i + 1) * DM_PADS) {
            snprintf(l, sizeof l, "%02d has a sample", last + 1);
            ui_message("Cannot shrink", l, "remove it first");
            break;
        }
        A.kit.size = (uint8_t)((i + 1) * DM_PADS);
        app_mark_kit();
        if (A.sel >= A.kit.size) A.sel = A.kit.size - 1;
        A.bank = A.sel / DM_PADS;
        break;
    }
    case 6:
        if (!ui_confirm("Clear kit", "Remove all samples", "from the kit?")) break;
        engine_kill_all();
        kit_release(&A.kit);
        {
            uint8_t size = A.kit.size;
            kit_defaults(&A.kit, A.proj.kit);
            A.kit.size = size;
        }
        app_mark_kit();
        break;
    case 7: {                               /* only when asked: never automatic */
        uint32_t bytes;
        int n;
        char l1[24], l2[24];
        app_save_now();
        gfx_clear();
        ui_title("Checking...");
        lcd_flush();
        n = project_unused_samples(A.proj.name, &A.kit, 0, &bytes);
        if (n <= 0) { ui_message("Unused samples", "None: every file in", "SAMPLES is in use"); break; }
        snprintf(l1, sizeof l1, "%d file%s, %uK", n, n > 1 ? "s" : "", (unsigned)((bytes + 1023) / 1024));
        snprintf(l2, sizeof l2, "not in the kit");
        if (!ui_confirm("Delete unused?", l1, l2)) break;
        gfx_clear();
        ui_title("Deleting...");
        lcd_flush();
        n = project_unused_samples(A.proj.name, &A.kit, 1, &bytes);
        if (n < 0) ui_message("Error", "could not delete", "every file");
        else {
            snprintf(l1, sizeof l1, "%d file%s deleted", n, n == 1 ? "" : "s");
            ui_message("Unused samples", l1, 0);
        }
        break;
    }
    case 8: {
        char l1[24], l2[24];
        snprintf(l1, sizeof l1, "Free %uK of %uK", (unsigned)(pool_free_bytes() / 1024),
                 (unsigned)(pool_size() / 1024));
        snprintf(l2, sizeof l2, "%d smp, %d stream", smp_count(), smp_streamed());
        if (sstream_ring_bytes())
            snprintf(l2 + strlen(l2), sizeof l2 - strlen(l2), " %uK", (unsigned)(sstream_ring_bytes() / 1024));
        ui_message("Sample memory", l1, l2);
        app_log_streams();
        break;
    }
    case 9: {                               /* only decides new samples; each sample keeps its choice */
        static const int kb[] = { 0, 16, 32, 48, 60, 64, 96, 128, 256, 512, 1024, 2048, 8192 };
        static char lab[sizeof kb / sizeof kb[0]][24];
        static const char *opt[sizeof kb / sizeof kb[0]];
        int n = sizeof kb / sizeof kb[0], i, cur = -1;
        for (i = 0; i < n; i++) {
            if (kb[i] == dm_ram_limit_kb) cur = i;
            if (!kb[i]) snprintf(lab[i], sizeof lab[i], "Stream all%s", cur == i ? " *" : "");
            else if (kb[i] == 8192) snprintf(lab[i], sizeof lab[i], "All in RAM%s", cur == i ? " *" : "");
            else snprintf(lab[i], sizeof lab[i], "Up to %dK in RAM%s", kb[i], cur == i ? " *" : "");
            opt[i] = lab[i];
        }
        i = ui_menu("New samples", opt, n, cur < 0 ? 4 : cur);
        if (i < 0) break;
        set_ram_limit(kb[i]);
        ui_message("RAM/stream limit", "For samples added", "from now (INFO F4)");
        break;
    }
    }
}
