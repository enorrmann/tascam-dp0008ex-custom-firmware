/* Tiny INI reader (see ini.h). */
#include <string.h>
#include "ini.h"
#include "dm.h"

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

int ini_parse(const char *path, ini_fn fn, void *ctx)
{
    char line[DM_PATH_MAX + 64], sect[32] = "";
    dmfile *f = dmf_open(path, DMF_READ);
    if (!f)
        return -1;
    while (dmf_gets(f, line, sizeof line)) {
        char *s = trim(line), *eq;
        if (!*s || *s == ';' || *s == '#')
            continue;
        if (*s == '[') {
            char *e = strchr(s, ']'), *p;
            if (e) *e = 0;
            dm_strlcpy(sect, trim(s + 1), sizeof sect);
            for (p = sect; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
            continue;
        }
        eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq = 0;
        fn(ctx, sect, trim(s), trim(eq + 1));
    }
    dmf_close(f);
    return 0;
}

const char *ini_next_int(const char *v, int *out)
{
    int neg = 0, n = 0, any = 0;
    while (*v == ' ' || *v == '\t' || *v == ',') v++;
    if (*v == '-') { neg = 1; v++; } else if (*v == '+') v++;
    while (*v >= '0' && *v <= '9') { n = n * 10 + (*v++ - '0'); any = 1; }
    *out = neg ? -n : n;
    return any ? v : 0;
}

int ini_int(const char *v)
{
    int n = 0;
    ini_next_int(v, &n);
    return n;
}
