/**
 * @file fnmatch.h
 * @brief File name and pathname pattern matching.
 */

#ifndef MINIOS_USER_FNMATCH_H
#define MINIOS_USER_FNMATCH_H

#include "user/include/features.h"

#define FNM_NOMATCH 1
#define FNM_PATHNAME 1
#define FNM_NOESCAPE 2
#define FNM_PERIOD 4
#define FNM_CASEFOLD 8
#define FNM_IGNORECASE FNM_CASEFOLD

MINIOS_POSIX_BEGIN

/**
 * @brief Matches the entire string against a shell pattern.
 * @param pattern NUL-terminated pattern.
 * @param string NUL-terminated input.
 * @param flags Matching and quoting options.
 * @return Zero for a match or FNM_NOMATCH otherwise.
 */
int fnmatch(const char* pattern, const char* string, int flags) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
