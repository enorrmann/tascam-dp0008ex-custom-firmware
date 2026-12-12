/* Small whole-file service on FatFs (kfile.h). */
#include <string.h>
#include <stdio.h>
#include "kernel.h"
#include "kfile.h"
#include "ff.h"

static int ready(void) { return fs_mounted(); }

int kf_exists(const char *path)
{
    FILINFO fi;
    if (!ready() || f_stat(path, &fi) != FR_OK) return 0;
    return (fi.fattrib & AM_DIR) ? 2 : 1;
}

int kf_mkdirs(const char *path)
{
    char p[256];
    size_t i, n = strlen(path);
    if (!ready()) return -1;
    if (n >= sizeof p) return -FR_INVALID_NAME;
    memcpy(p, path, n + 1);
    for (i = 1; i <= n; i++) {
        if (p[i] == '/' || p[i] == 0) {
            char c = p[i];
            FRESULT fr;
            p[i] = 0;
            fr = f_mkdir(p);
            if (fr != FR_OK && fr != FR_EXIST) return -(int)fr;
            p[i] = c;
        }
    }
    return 0;
}

int kf_read(const char *path, void *buf, uint32_t max)
{
    FIL f;
    UINT got = 0;
    FRESULT fr;
    if (!ready()) return -1;
    if ((fr = f_open(&f, path, FA_READ)) != FR_OK) return -(int)fr;
    fr = f_read(&f, buf, max, &got);
    f_close(&f);
    return fr == FR_OK ? (int)got : -(int)fr;
}

int kf_write(const char *path, const void *buf, uint32_t n)
{
    char tmp[260];
    FIL f;
    UINT put = 0;
    FRESULT fr, fc;
    if (!ready()) return -1;
    snprintf(tmp, sizeof tmp, "%s.TMP", path);
    if ((fr = f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS)) != FR_OK) return -(int)fr;
    fr = f_write(&f, buf, n, &put);
    fc = f_close(&f);
    if (fr == FR_OK && put != n) fr = FR_DENIED;          /* card full */
    if (fr == FR_OK) fr = fc;
    if (fr != FR_OK) {
        f_unlink(tmp);
        return -(int)fr;
    }
    f_unlink(path);
    fr = f_rename(tmp, path);
    return fr == FR_OK ? 0 : -(int)fr;
}

int kf_remove(const char *path)
{
    FRESULT fr;
    if (!ready()) return -1;
    fr = f_unlink(path);
    return fr == FR_OK ? 0 : -(int)fr;
}

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int ends_with(const char *s, const char *e)
{
    size_t a = strlen(s), b = strlen(e), i;
    if (b > a) return 0;
    for (i = 0; i < b; i++)
        if (lc(s[a - b + i]) != lc(e[i])) return 0;
    return 1;
}

static int cmp(const char *a, const char *b)
{
    for (; *a && lc(*a) == lc(*b); a++, b++) ;
    return lc(*a) - lc(*b);
}

int kf_list(const char *dir, const char *ext, char *names, int max, int len)
{
    DIR d;
    FILINFO fi;
    int n = 0, i, j;
    if (!ready() || f_opendir(&d, dir) != FR_OK) return 0;
    while (n < max && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        int isdir = (fi.fattrib & AM_DIR) != 0;
        if (fi.fname[0] == '.' || (fi.fattrib & (AM_HID | AM_SYS))) continue;
        if (ext ? (isdir || !ends_with(fi.fname, ext)) : !isdir) continue;
        if ((int)strlen(fi.fname) >= len) continue;
        strcpy(names + n * len, fi.fname);
        n++;
    }
    f_closedir(&d);
    for (i = 1; i < n; i++)                               /* insertion sort, few names */
        for (j = i; j > 0 && cmp(names + (j - 1) * len, names + j * len) > 0; j--) {
            char t[256];
            memcpy(t, names + j * len, len);
            memcpy(names + j * len, names + (j - 1) * len, len);
            memcpy(names + (j - 1) * len, t, len);
        }
    return n;
}
