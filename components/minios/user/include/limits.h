/**
 * @file limits.h
 * @brief Native integer bounds and supported fixed POSIX limits.
 */

#ifndef MINIOS_USER_LIMITS_H
#define MINIOS_USER_LIMITS_H

/*
 * Use the target compiler's integer widths and plain character signedness.
 */
#define NZERO 20
#define PIPE_BUF 4096
#define CHAR_BIT __CHAR_BIT__
#define SCHAR_MAX __SCHAR_MAX__
#define SCHAR_MIN (-SCHAR_MAX - 1)
#define UCHAR_MAX (2 * SCHAR_MAX + 1)
#ifdef __CHAR_UNSIGNED__
#define CHAR_MIN 0
#define CHAR_MAX UCHAR_MAX
#else
#define CHAR_MIN SCHAR_MIN
#define CHAR_MAX SCHAR_MAX
#endif
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_utf8
#define MB_LEN_MAX 4
#else
#define MB_LEN_MAX 1
#endif
#define SHRT_MAX __SHRT_MAX__
#define SHRT_MIN (-SHRT_MAX - 1)
#define USHRT_MAX (2 * SHRT_MAX + 1)
#define INT_MAX __INT_MAX__
#define INT_MIN (-INT_MAX - 1)
#define UINT_MAX (2U * INT_MAX + 1U)
#define LONG_MAX __LONG_MAX__
#define LONG_MIN (-LONG_MAX - 1L)
#define ULONG_MAX (2UL * LONG_MAX + 1UL)
#define LLONG_MAX __LONG_LONG_MAX__
#define LLONG_MIN (-LLONG_MAX - 1LL)
#define ULLONG_MAX (2ULL * LLONG_MAX + 1ULL)
#define SSIZE_MAX LONG_MAX

/*
 * Minimum guarantees and the limits implemented by the native SDK.
 */
#define _POSIX_HOST_NAME_MAX 255
#define _POSIX_MQ_OPEN_MAX 8
#define _POSIX_MQ_PRIO_MAX 32
#define _POSIX_SEM_VALUE_MAX 32767
#define _POSIX_SSIZE_MAX 32767
#define _POSIX_SYMLINK_MAX 255
#define _POSIX_SYMLOOP_MAX 8
#define _POSIX_THREAD_DESTRUCTOR_ITERATIONS 4
#define _POSIX_THREAD_KEYS_MAX 128
#define _POSIX_TTY_NAME_MAX 9
#define _XOPEN_IOV_MAX 16

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_mqueue
#define MQ_PRIO_MAX 32768
#endif

#define HOST_NAME_MAX 255
#define NL_ARGMAX 32
#define IOV_MAX 1024
#define PTHREAD_DESTRUCTOR_ITERATIONS 4
#define PTHREAD_KEYS_MAX 128
#define TTY_NAME_MAX 32
#define SEM_VALUE_MAX INT_MAX

/*
 * Stored target bytes exclude the terminator. The traversal limit counts
 * substitutions across the entire pathname, including intermediate links.
 */
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
#define SYMLINK_MAX 255
#define SYMLOOP_MAX 40
#endif

#endif  // MINIOS_USER_LIMITS_H
