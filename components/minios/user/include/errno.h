/**
 * @file errno.h
 * @brief Thread-local POSIX error indicator and supported error values.
 */

#ifndef MINIOS_USER_ERRNO_H
#define MINIOS_USER_ERRNO_H

#include "user/include/features.h"

/**
 * @brief Returns the calling thread's errno storage for its lifetime.
 */
MINIOS_POSIX_EXTERN int* MiniOSErrno() MINIOS_POSIX_NOEXCEPT;

#define errno (*MiniOSErrno())
#define EPERM 1
#define ENOLCK 37
#define ENOENT 2
#define EINTR 4
#define EIO 5
#define E2BIG 7
#define ENOEXEC 8
#define ESRCH 3
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define EWOULDBLOCK EAGAIN
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ESPIPE 29
#define EPIPE 32
#define ERANGE 34
#define ENOSPC 28
#define EROFS 30
#define EACCES 13
#define EDEADLK 35
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define ELOOP 40
#define EDOM 33
#define EOVERFLOW 75
#define EILSEQ 84
#define ENOTSOCK 88
#define EDESTADDRREQ 89
#define EMSGSIZE 90
#define ENOPROTOOPT 92
#define EPROTONOSUPPORT 93
#define ESOCKTNOSUPPORT 94
#define ENOTSUP 95
#define EOPNOTSUPP ENOTSUP
#define EAFNOSUPPORT 97
#define ECANCELED 125
#define EADDRINUSE 98
#define EADDRNOTAVAIL 99
#define ENETUNREACH 101
#define ECONNRESET 104
#define EISCONN 106
#define ENOTCONN 107
#define ETIMEDOUT 110
#define ECONNREFUSED 111
#define EALREADY 114
#define EINPROGRESS 115

#endif
