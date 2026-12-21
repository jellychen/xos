/**
 * @file glob.h
 * @brief Native pathname expansion and ownership of its results.
 */

#ifndef MINIOS_USER_GLOB_H
#define MINIOS_USER_GLOB_H

#include "user/include/features.h"

#include <stddef.h>

#define GLOB_APPEND 1
#define GLOB_DOOFFS 2
#define GLOB_ERR 4
#define GLOB_MARK 8
#define GLOB_NOCHECK 16
#define GLOB_NOESCAPE 32
#define GLOB_NOSORT 64

#define GLOB_ABORTED 1
#define GLOB_NOMATCH 2
#define GLOB_NOSPACE 3

/**
 * @brief Caller-owned descriptor of an expansion, including partial results.
 */
typedef struct {
    /**
     * @brief Number of paths, excluding reserved slots and the terminator.
     */
    size_t gl_pathc;

    /**
     * @brief Owned, null-terminated vector with one allocation per path.
     */
    char** gl_pathv;

    /**
     * @brief Leading null slots requested with GLOB_DOOFFS.
     */
    size_t gl_offs;
} glob_t;

MINIOS_POSIX_BEGIN

/**
 * @brief Expands pathname components using the current directory and locale.
 * @param pattern NUL-terminated pattern.
 * @param flags Ordering, quoting and error options.
 * @param errfunc Optional search error callback returning nonzero to abort.
 * @param pglob Output or prior expansion when appending.
 * @return Zero, GLOB_ABORTED, GLOB_NOMATCH or GLOB_NOSPACE.
 */
int glob(const char* pattern, int flags, int (*errfunc)(const char*, int), glob_t* pglob)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases a previous expansion while preserving errno.
 * @param pglob Result of a completed or interrupted glob call.
 */
void globfree(glob_t* pglob) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
