/*
 * Platform interface of the core: files, directories, sample memory.
 * Implemented by app/ui/io_fatfs.c on the DP-008EX and host/io_host.c on
 * the PC.  Paths use '/' and are absolute ("/DRUMS/...").
 */
#ifndef DMIO_H
#define DMIO_H

#include <stdint.h>
#include <stdarg.h>

typedef struct dmfile dmfile;

enum { DMF_READ, DMF_WRITE /* create / truncate */ };

dmfile  *dmf_open(const char *path, int mode);
void     dmf_close(dmfile *f);
int      dmf_read(dmfile *f, void *buf, uint32_t n);       /* bytes read, < 0 error */
int      dmf_write(dmfile *f, const void *buf, uint32_t n);
int      dmf_seek(dmfile *f, uint32_t off);                /* 0 = ok */
uint32_t dmf_size(dmfile *f);
/* read-only file that will seek a lot (streaming): build the cluster map so
 * a seek reads nothing from the card.  0 = ok (else seeks still work, slower) */
int      dmf_fastseek(dmfile *f);
/* new empty file opened for writing: reserve size bytes in one contiguous
 * run of clusters (sequential on the card).  0 = ok; else writes allocate
 * as usual */
int      dmf_expand(dmfile *f, uint32_t size);
/* runs of clusters the file is in (1 = contiguous on the card); 0 = error */
int      dm_fragments(const char *path);
/* streaming: n bytes of little-endian int16 samples at file offset off
 * straight into dst in CPU order (on the unit: raw sector read through the
 * fast-seek map, bytes swapped by the SD receive loop).  off and n
 * multiples of 512, dst 4-aligned, within one run of clusters.  Returns n,
 * or -1 when it cannot (the caller reads the normal way) */
int      dmf_read_le16(dmfile *f, uint32_t off, void *dst, uint32_t n);
int      dmf_gets(dmfile *f, char *buf, int n);            /* one line without CR/LF, 0 at EOF */
int      dmf_printf(dmfile *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* directories */
typedef struct { char name[256]; uint32_t size; int dir; } dm_dirent;   /* FAT LFN: up to 255 */
typedef struct dmdir dmdir;
dmdir *dmd_open(const char *path);
int    dmd_read(dmdir *d, dm_dirent *e);                   /* 1 = got one, skips "." ".." */
void   dmd_close(dmdir *d);
int    dm_mkdir(const char *path);                         /* 0 = ok or exists */
int    dm_exists(const char *path);                        /* 1 file, 2 dir, 0 none */
int    dm_remove(const char *path);                        /* file or empty dir, 0 = ok */
int    dm_rename(const char *from, const char *to);        /* 0 = ok */
/* size + modification stamp (date << 16 | time on FAT); 0 = ok */
int    dm_stat(const char *path, uint32_t *size, uint32_t *stamp);

/* a fault the app must not hide (no fallback): stops it with the message (unit: panic; PC: abort) */
void     dm_fatal(const char *what, int code) __attribute__((noreturn));

/* sample memory (big, not the task heap) */
void    *dm_alloc(uint32_t bytes);
void     dm_free(void *p);
uint32_t dm_mem_free(void);

/* one owner at a time of shared work buffers (wavconv resampler) */
void dm_lock(int on);

/* progress / yield during long loads (may be a no-op) */
void dm_progress(const char *what, uint32_t done, uint32_t total);

#endif
