/* C library subset of the filesystem handler (libc.c): time() is the local time in seconds since
 * 1970-01-01, as libhfs takes it without a time zone function */
#ifndef LIBC_TIME_H
#define LIBC_TIME_H
typedef long time_t;
time_t time(time_t *t);
#endif
