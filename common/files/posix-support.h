/**
 * @file posix-support.h
 * @brief Identifies native file operations without assuming all Unix compilers define __unix__.
 */

#ifndef COMMON_FILES_POSIX_SUPPORT_H
#define COMMON_FILES_POSIX_SUPPORT_H

#if !defined(_WIN32) && !defined(__wasi__) &&                                            \
    (defined(__unix__) || defined(__APPLE__) || defined(__sun) || defined(_AIX) ||       \
     defined(__HAIKU__) || defined(__CYGWIN__) || defined(__EMSCRIPTEN__) || defined(__BSD__))
#include <fcntl.h>

/**
 * @brief The runtime exposes POSIX file metadata and descriptor operations.
 */
#define COMMON_HAS_POSIX_FILES

#if defined(O_DIRECTORY) && defined(O_CLOEXEC) && defined(O_NOFOLLOW) && defined(AT_FDCWD) && \
    defined(AT_SYMLINK_NOFOLLOW)
/**
 * @brief Directories can be traversed relative to an open parent without following symlinks.
 */
#define COMMON_HAS_POSIX_DIRECTORY
#endif
#endif

#endif  // COMMON_FILES_POSIX_SUPPORT_H
