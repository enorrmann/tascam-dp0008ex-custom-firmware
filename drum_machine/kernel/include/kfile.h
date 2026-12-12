/*
 * Small file service on top of FatFs (kernel/src/kfile.c), for settings,
 * presets and other files an application reads or writes whole.
 * Paths are absolute ("/JT4000/BANK.SYX").  Results: 0 = ok, < 0 = error
 * (-1 no card, else -FatFs result).  Call from tasks only (not the audio path).
 */
#ifndef KFILE_H
#define KFILE_H

#include <stdint.h>
#include <stddef.h>

int  kf_exists(const char *path);                           /* 1 file, 2 dir, 0 none */
int  kf_mkdirs(const char *path);                           /* creates every missing folder of path */
/* whole file into buf (at most max bytes); bytes read or < 0 */
int  kf_read(const char *path, void *buf, uint32_t max);
/* writes the file safely: "<path>.TMP" first, then renamed over path */
int  kf_write(const char *path, const void *buf, uint32_t n);
int  kf_remove(const char *path);
/* names in dir ending in ext (case ignored, "" = all files, NULL = folders),
 * sorted; fills up to max names of up to len bytes; returns the count */
int  kf_list(const char *dir, const char *ext, char *names, int max, int len);

#endif
