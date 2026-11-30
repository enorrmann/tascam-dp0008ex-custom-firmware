/*
 * Tiny INI reader: "[section]", "key = value", comments with ';' or '#'.
 * The callback gets every key with the current section (lower case).
 */
#ifndef INI_H
#define INI_H

#include "dmio.h"

typedef void (*ini_fn)(void *ctx, const char *section, const char *key, const char *value);
int  ini_parse(const char *path, ini_fn fn, void *ctx);     /* 0 = ok, -1 no file */
int  ini_int(const char *v);                                /* decimal, optional sign */
const char *ini_next_int(const char *v, int *out);         /* for "1 2 3" lists */

#endif
