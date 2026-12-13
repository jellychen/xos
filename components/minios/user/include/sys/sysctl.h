/**
 * @file sysctl.h
 * @brief Named system-wide runtime settings.
 */

#ifndef MINIOS_USER_SYS_SYSCTL_H
#define MINIOS_USER_SYS_SYSCTL_H

#include "user/include/features.h"
#include "user/include/sys/types.h"

MINIOS_POSIX_BEGIN

/**
 * @brief Reads an integer setting, replaces it, or exchanges it atomically.
 * @details Pass null output with a length pointer to query the required size.
 */
int sysctlbyname(const char* name, void* output, size_t* length, const void* input, size_t bytes)
    MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
