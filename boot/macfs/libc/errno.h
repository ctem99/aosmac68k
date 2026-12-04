/* C library subset of the filesystem handler (libc.c): error numbers libhfs and the HFS+ library use */
#ifndef LIBC_ERRNO_H
#define LIBC_ERRNO_H
extern int errno;
#define ENOENT 2
#define EIO 5
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENOSPC 28
#define EROFS 30
#define EAGAIN 35
#define ENAMETOOLONG 63
#define ENOTEMPTY 66
#endif
