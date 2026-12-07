/**
 * @file stdio.h
 * @brief POSIX filesystem functions traditionally declared by stdio.h.
 */

#ifndef MINIOS_USER_STDIO_H
#define MINIOS_USER_STDIO_H

#include "user/include/features.h"

MINIOS_POSIX_BEGIN

/**
 * @brief Renames a file or directory within the mounted filesystem.
 * @param old_path Current pathname.
 * @param new_path Replacement pathname.
 * @return Zero or -1 with errno set.
 */
int rename(const char* old_path, const char* new_path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Renames a file or directory using independent directory bases.
 * @param old_dirfd Existing name's directory descriptor or AT_FDCWD.
 * @param old_path Existing pathname.
 * @param new_dirfd Destination directory descriptor or AT_FDCWD.
 * @param new_path Replacement pathname.
 * @return Zero or -1 with errno set.
 */
int renameat(int old_dirfd, const char* old_path, int new_dirfd, const char* new_path)
    MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
