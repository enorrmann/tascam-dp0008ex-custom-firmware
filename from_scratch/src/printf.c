/* Small vsnprintf: %d %i %u %x %X %c %s %p %%, flags '-' '0', width,
 * precision for strings, 'l' and 'h' length modifiers (32-bit target). */
#include <stdio.h>
#include <stdint.h>

struct out { char *buf; size_t size, n; };

static void put(struct out *o, char c)
{
    if (o->n + 1 < o->size) o->buf[o->n] = c;
    o->n++;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    char tmp[12];

    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(&o, *fmt); continue; }
        fmt++;
        int left = 0, zero = 0, plus = 0, width = 0, prec = -1;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '+') plus = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l' || *fmt == 'h') fmt++;

        const char *s = tmp;
        int len = 0, neg = 0;
        switch (*fmt) {
        case 'd': case 'i': {
            int32_t v = va_arg(ap, int32_t);
            uint32_t u = (uint32_t)v;
            if (v < 0) { neg = 1; u = (uint32_t)(-v); }
            char *p = tmp + sizeof tmp;
            do { *--p = (char)('0' + u % 10); u /= 10; } while (u);
            s = p; len = (int)(tmp + sizeof tmp - p);
            break;
        }
        case 'u': case 'x': case 'X': case 'p': {
            uint32_t u = va_arg(ap, uint32_t);
            unsigned base = (*fmt == 'u') ? 10 : 16;
            const char *dig = (*fmt == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            if (*fmt == 'p') { zero = 1; width = 8; }
            char *p = tmp + sizeof tmp;
            do { *--p = dig[u % base]; u /= base; } while (u);
            s = p; len = (int)(tmp + sizeof tmp - p);
            break;
        }
        case 'c':
            tmp[0] = (char)va_arg(ap, int); len = 1;
            break;
        case 's':
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            while (s[len] && (prec < 0 || len < prec)) len++;
            zero = 0;
            break;
        case '%':
            tmp[0] = '%'; len = 1;
            break;
        case 0:
            fmt--;
            continue;
        default:
            tmp[0] = '?'; len = 1;
            break;
        }
        char sign = neg ? '-' : (plus && (*fmt == 'd' || *fmt == 'i')) ? '+' : 0;
        int pad = width - len - (sign != 0);
        if (!left && !zero) while (pad-- > 0) put(&o, ' ');
        if (sign) put(&o, sign);
        if (!left && zero) while (pad-- > 0) put(&o, '0');
        for (int i = 0; i < len; i++) put(&o, s[i]);
        if (left) while (pad-- > 0) put(&o, ' ');
    }
    if (o.size) o.buf[o.n < o.size ? o.n : o.size - 1] = 0;
    return (int)o.n;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
