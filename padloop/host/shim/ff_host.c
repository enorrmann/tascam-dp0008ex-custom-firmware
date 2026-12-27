/* PADLOOP host tests: ff.h over stdio */
#include <sys/stat.h>
#include <unistd.h>
#include "ff.h"

FRESULT f_open(FIL *fp, const char *path, BYTE mode)
{
    fp->f = fopen(path, (mode & FA_WRITE) ? "w+b" : "rb");
    return fp->f ? FR_OK : FR_NO_FILE;
}
FRESULT f_close(FIL *fp) { return fclose(fp->f) ? FR_DISK_ERR : FR_OK; }
FRESULT f_read(FIL *fp, void *b, UINT n, UINT *got) { *got = (UINT)fread(b, 1, n, fp->f); return FR_OK; }
FRESULT f_write(FIL *fp, const void *b, UINT n, UINT *put) { *put = (UINT)fwrite(b, 1, n, fp->f); return FR_OK; }
FRESULT f_lseek(FIL *fp, FSIZE_t ofs) { return fseek(fp->f, (long)ofs, SEEK_SET) ? FR_DISK_ERR : FR_OK; }
FRESULT f_unlink(const char *path) { return unlink(path) ? FR_NO_FILE : FR_OK; }
FRESULT f_rename(const char *a, const char *b) { return rename(a, b) ? FR_DENIED : FR_OK; }
FRESULT f_expand(FIL *fp, FSIZE_t size, BYTE opt) { (void)fp, (void)size, (void)opt; return FR_OK; }
FRESULT f_truncate(FIL *fp) { fflush(fp->f); return ftruncate(fileno(fp->f), ftell(fp->f)) ? FR_DISK_ERR : FR_OK; }
FSIZE_t f_size_(FIL *fp)
{
    struct stat s;
    fflush(fp->f);
    return fstat(fileno(fp->f), &s) ? 0 : (FSIZE_t)s.st_size;
}
FRESULT f_stat(const char *path, FILINFO *fi)
{
    struct stat s;
    if (stat(path, &s)) return FR_NO_FILE;
    fi->fsize = (FSIZE_t)s.st_size;
    fi->fattrib = S_ISDIR(s.st_mode) ? AM_DIR : 0;
    return FR_OK;
}
