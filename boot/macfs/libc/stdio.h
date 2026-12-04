/* C library subset of the filesystem handler (libc.c): the HFS+ library formats two names with snprintf;
 * its printf calls are in debug code that is not built */
#ifndef LIBC_STDIO_H
#define LIBC_STDIO_H
#include <stddef.h>
#include <stdarg.h>
int snprintf(char *buf, size_t n, const char *fmt, ...);
int printf(const char *fmt, ...);
#endif
