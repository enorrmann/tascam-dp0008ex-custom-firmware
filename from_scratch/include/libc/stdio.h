/* Minimal freestanding <stdio.h> for the DP-008EX kernel (src/printf.c). */
#ifndef KLIBC_STDIO_H
#define KLIBC_STDIO_H
#include <stddef.h>
#include <stdarg.h>
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#endif
