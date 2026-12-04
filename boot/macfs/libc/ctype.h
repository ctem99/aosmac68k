#ifndef LIBC_CTYPE_H
#define LIBC_CTYPE_H
static inline int isprint(int c) { return c >= 32 && c < 127; }
static inline int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
#endif
