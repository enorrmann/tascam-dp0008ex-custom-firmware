/* PADLOOP host tests: the few FatFs calls ui/wav.c and ui/wout.c make, over stdio (paths taken as they are). */
#ifndef FF_H
#define FF_H
#include <stdio.h>
#include <stdint.h>
typedef unsigned int UINT;
typedef uint8_t BYTE;
typedef uint32_t DWORD;
typedef uint32_t FSIZE_t;
typedef enum { FR_OK = 0, FR_DISK_ERR, FR_NO_FILE = 4, FR_DENIED = 7 } FRESULT;
typedef struct { FILE *f; } FIL;
typedef struct { FSIZE_t fsize; BYTE fattrib; char fname[256], altname[13]; } FILINFO;
#define FA_READ 0x01
#define FA_WRITE 0x02
#define FA_CREATE_ALWAYS 0x08
#define FA_OPEN_APPEND 0x30
#define AM_DIR 0x10
#define AM_HID 0x02
#define AM_SYS 0x04
FRESULT f_open(FIL *fp, const char *path, BYTE mode);
FRESULT f_close(FIL *fp);
FRESULT f_read(FIL *fp, void *b, UINT n, UINT *got);
FRESULT f_write(FIL *fp, const void *b, UINT n, UINT *put);
FRESULT f_lseek(FIL *fp, FSIZE_t ofs);
FRESULT f_unlink(const char *path);
FRESULT f_rename(const char *a, const char *b);
FRESULT f_stat(const char *path, FILINFO *fi);
FRESULT f_expand(FIL *fp, FSIZE_t size, BYTE opt);
FRESULT f_truncate(FIL *fp);
FSIZE_t f_size_(FIL *fp);
#define f_size(fp) f_size_((FIL *)(fp))
#endif
