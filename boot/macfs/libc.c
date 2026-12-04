/* C library subset for the ported filesystem code (libhfs, the NetBSD HFS+ library) inside the AmigaOS
 * handler: memory from an exec memory pool (CreatePool, exec.library V39), memory and string functions,
 * the clock from dos.library DateStamp(), and a snprintf for unsigned numbers and strings. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "macfs.h"
#include "amiga.h"

int errno;

/* Each block carries its size in the eight bytes before it, so blocks stay aligned to eight bytes
 * (FileLock and FileInfoBlock addresses become BPTRs) */
void *malloc(size_t n)
{
	u32 *p;
	if (n > 0x7FFFFFF0) return 0;
	p = (u32 *)AllocPooled(g_pool, n + 8);
	if (!p) return 0;
	p[0] = (u32)n + 8;
	return p + 2;
}

void free(void *ptr)
{
	u32 *p = ptr;
	if (p) FreePooled(g_pool, p - 2, p[-2]);
}

void *calloc(size_t n, size_t size)
{
	void *p = malloc(n * size);
	if (p) memset(p, 0, n * size);
	return p;
}

void *realloc(void *ptr, size_t n)
{
	u32 old = ptr ? ((u32 *)ptr)[-2] - 8 : 0;
	void *p = malloc(n);
	if (!p) return 0;
	if (ptr) { memcpy(p, ptr, old < n ? old : n); free(ptr); }
	return p;
}

void abort(void) { for (;;) Wait(0); }

void *memcpy(void *d, const void *s, size_t n)
{
	if (n >= 64) CopyMem((void *)s, d, n);
	else { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	u8 *a = d;
	const u8 *b = s;
	if (a < b) while (n--) *a++ = *b++;
	else { a += n; b += n; while (n--) *--a = *--b; }
	return d;
}

void *memset(void *d, int c, size_t n)
{
	u8 *a = d;
	while (n--) *a++ = (u8)c;
	return d;
}

int memcmp(const void *x, const void *y, size_t n)
{
	const u8 *a = x, *b = y;
	for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
	return 0;
}

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }

char *strncpy(char *d, const char *s, size_t n)
{
	size_t i = 0;
	for (; i < n && s[i]; i++) d[i] = s[i];
	for (; i < n; i++) d[i] = 0;
	return d;
}

int strcmp(const char *a, const char *b)
{
	for (; *a && *a == *b; a++, b++) ;
	return (u8)*a - (u8)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
	for (; n && *a && *a == *b; a++, b++, n--) ;
	return n ? (u8)*a - (u8)*b : 0;
}

char *strchr(const char *s, int c)
{
	for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}

char *strrchr(const char *s, int c)
{
	const char *r = 0;
	for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; }
}

int atoi(const char *s)
{
	int v = 0;
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	return v;
}

/* Shell sort: libhfs sorts the buckets of its block cache (at most 128) before a flush */
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	u8 *b = base, tmp;
	size_t gap, i, j, k;
	for (gap = n / 2; gap; gap /= 2)
		for (i = gap; i < n; i++)
			for (j = i; j >= gap && cmp(b + (j - gap) * size, b + j * size) > 0; j -= gap)
				for (k = 0; k < size; k++) { tmp = b[(j - gap) * size + k]; b[(j - gap) * size + k] = b[j * size + k]; b[j * size + k] = tmp; }
}

time_t time(time_t *t)
{
	time_t now = (time_t)(sys_time() + 252460800u);
	if (t) *t = now;
	return now;
}

/* %s, %u, %lu, %d and %ld */
int snprintf(char *buf, size_t n, const char *fmt, ...)
{
	va_list ap;
	size_t o = 0;
	va_start(ap, fmt);
	for (; *fmt; fmt++) {
		char tmp[12];
		const char *s = tmp;
		int k = 0;
		if (*fmt != '%') { if (o + 1 < n) buf[o] = *fmt; o++; continue; }
		fmt++;
		if (*fmt == 'l') fmt++;
		if (*fmt == 's') s = va_arg(ap, const char *);
		else if (*fmt == 'u' || *fmt == 'd') {
			unsigned long v = va_arg(ap, unsigned long);
			char rev[12];
			do rev[k++] = (char)('0' + v % 10); while (v /= 10);
			while (k) *((char *)s++) = rev[--k];
			*(char *)s = 0; s = tmp;
		} else { tmp[0] = *fmt; tmp[1] = 0; }
		for (; *s; s++) { if (o + 1 < n) buf[o] = *s; o++; }
	}
	va_end(ap);
	if (n) buf[o < n ? o : n - 1] = 0;
	return (int)o;
}

int printf(const char *fmt, ...) { (void)fmt; return 0; }
