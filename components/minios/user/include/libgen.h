/**
 * @file libgen.h
 * @brief Lexical pathname operations that never access the file system.
 */

#ifndef MINIOS_USER_LIBGEN_H
#define MINIOS_USER_LIBGEN_H

#include "user/include/features.h"

MINIOS_POSIX_BEGIN

/**
 * @brief Removes trailing separators and locates the last component.
 * @param path Mutable pathname or null for the current directory.
 * @return Borrowed component in path or a constant dot or root string.
 */
char* basename(char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes the last component without resolving symbolic links or dot components.
 * @param path Mutable pathname or null for the current directory.
 * @return Borrowed directory in path or a constant dot or root string.
 */
char* dirname(char* path) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END
#endif
