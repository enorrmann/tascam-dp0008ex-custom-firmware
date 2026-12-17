/* dmio.h on the PC: the SD card root is a directory (DM_HOST_ROOT). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dmio.h"
#include "engine.h"

static char root[512] = "sdroot";

void host_set_root(const char *r) { snprintf(root, sizeof root, "%s", r); }

static void full(char *d, size_t n, const char *p) { snprintf(d, n, "%s%s", root, p); }

struct dmfile { FILE *f; };
struct dmdir { DIR *d; char path[1024]; };

dmfile *dmf_open(const char *path, int mode)
{
    char p[1024];
    FILE *f;
    full(p, sizeof p, path);
    f = fopen(p, mode == DMF_WRITE ? "wb" : "rb");
    if (!f) return 0;
    dmfile *r = malloc(sizeof *r);
    r->f = f;
    return r;
}
void dmf_close(dmfile *f) { fclose(f->f); free(f); }
int dmf_read(dmfile *f, void *b, uint32_t n) { return (int)fread(b, 1, n, f->f); }
int dmf_write(dmfile *f, const void *b, uint32_t n) { return (int)fwrite(b, 1, n, f->f); }
int dmf_seek(dmfile *f, uint32_t off) { return fseek(f->f, off, SEEK_SET); }
uint32_t dmf_size(dmfile *f)
{
    long c = ftell(f->f), s;
    fseek(f->f, 0, SEEK_END);
    s = ftell(f->f);
    fseek(f->f, c, SEEK_SET);
    return (uint32_t)s;
}
int dmf_gets(dmfile *f, char *b, int n)
{
    if (!fgets(b, n, f->f)) return 0;
    b[strcspn(b, "\r\n")] = 0;
    return 1;
}
int dmf_printf(dmfile *f, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vfprintf(f->f, fmt, ap);
    va_end(ap);
    return r;
}

dmdir *dmd_open(const char *path)
{
    char p[1024];
    DIR *d;
    full(p, sizeof p, path);
    d = opendir(p);
    if (!d) return 0;
    dmdir *r = malloc(sizeof *r);
    r->d = d;
    snprintf(r->path, sizeof r->path, "%s", p);
    return r;
}
int dmd_read(dmdir *d, dm_dirent *e)
{
    struct dirent *x;
    while ((x = readdir(d->d))) {
        if (!strcmp(x->d_name, ".") || !strcmp(x->d_name, "..")) continue;
        snprintf(e->name, sizeof e->name, "%s", x->d_name);
        e->dir = x->d_type == DT_DIR;
        e->size = 0;
        {
            char q[1300];
            struct stat st;
            snprintf(q, sizeof q, "%s/%s", d->path, x->d_name);
            if (!stat(q, &st)) e->size = (uint32_t)st.st_size;
        }
        return 1;
    }
    return 0;
}
void dmd_close(dmdir *d) { closedir(d->d); free(d); }
int dm_mkdir(const char *path)
{
    char p[1024];
    full(p, sizeof p, path);
    return mkdir(p, 0777) == 0 || access(p, F_OK) == 0 ? 0 : -1;
}
int dm_exists(const char *path)
{
    char p[1024];
    struct stat st;
    full(p, sizeof p, path);
    if (stat(p, &st)) return 0;
    return S_ISDIR(st.st_mode) ? 2 : 1;
}
int dm_stat(const char *path, uint32_t *size, uint32_t *stamp)
{
    char p[1024];
    struct stat st;
    full(p, sizeof p, path);
    if (stat(p, &st)) return -1;
    *size = (uint32_t)st.st_size;
    *stamp = (uint32_t)st.st_mtime;
    return 0;
}
int dm_remove(const char *path)
{
    char p[1024];
    full(p, sizeof p, path);
    return remove(p);
}
int dm_rename(const char *a, const char *b)
{
    char p[1024], q[1024];
    full(p, sizeof p, a);
    full(q, sizeof q, b);
    return rename(p, q);
}

void dm_fatal(const char *what, int code) { fprintf(stderr, "fatal: %s: %d\n", what, code); abort(); }
void *dm_alloc(uint32_t n) { return malloc(n); }
void dm_free(void *p) { free(p); }
uint32_t dm_mem_free(void) { return 1u << 30; }
void dm_progress(const char *w, uint32_t d, uint32_t t) { (void)w; (void)d; (void)t; }
void dm_sleep_ms(uint32_t ms) { (void)ms; }
int dmf_fastseek(dmfile *f) { (void)f; return 0; }
void dm_lock(int on) { (void)on; }
int dmf_expand(dmfile *f, uint32_t size) { (void)f; (void)size; return 0; }
int dm_fragments(const char *path) { return dm_exists(path) ? 1 : 0; }
int dmf_read_le16(dmfile *f, uint32_t off, void *dst, uint32_t n)
{
    uint8_t *b = dst;
    uint32_t i;
    if ((off & 511) || (n & 511) || ((uintptr_t)dst & 3) || fseek(f->f, off, SEEK_SET)) return -1;
    if (fread(dst, 1, n, f->f) != n) {
        /* the last sector of the file may be short: what is there, zeros after */
        long have = ftell(f->f) - (long)off;
        if (have < 0) return -1;
        memset(b + have, 0, n - (uint32_t)have);
    }
    for (i = 0; i + 1 < n; i += 2) {          /* little-endian -> host order */
        uint16_t v = (uint16_t)(b[i] | b[i + 1] << 8);
        memcpy(b + i, &v, 2);
    }
    return (int)n;
}
uint32_t dm_us(void) { return 0; }
