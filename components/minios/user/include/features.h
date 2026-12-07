/**
 * @file features.h
 * @brief Language-neutral linkage for the public C and C++ POSIX headers.
 */

#ifndef MINIOS_USER_FEATURES_H
#define MINIOS_USER_FEATURES_H

#if defined(__cplusplus)
#define MINIOS_POSIX_EXTERN extern "C"
#define MINIOS_POSIX_BEGIN extern "C" {
#define MINIOS_POSIX_END }
#define MINIOS_POSIX_NOEXCEPT noexcept
#define MINIOS_POSIX_NORETURN [[noreturn]]
#define MINIOS_POSIX_STATIC_ASSERT static_assert
#else
#define MINIOS_POSIX_EXTERN extern
#define MINIOS_POSIX_BEGIN
#define MINIOS_POSIX_END
#define MINIOS_POSIX_NOEXCEPT
#define MINIOS_POSIX_NORETURN _Noreturn
#define MINIOS_POSIX_STATIC_ASSERT _Static_assert
#endif

#endif
