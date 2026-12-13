/**
 * @file creat.cc
 * @brief Common POSIX file creation entry point for native applications.
 */

#include "user/include/fcntl.h"

extern "C" int creat(const char* path, mode_t mode) noexcept {
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}
