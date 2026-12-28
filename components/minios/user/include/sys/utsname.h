/**
 * @file utsname.h
 * @brief Native system identification returned by the running kernel.
 */

#ifndef MINIOS_USER_SYS_UTSNAME_H
#define MINIOS_USER_SYS_UTSNAME_H

#include "user/include/features.h"

/**
 * @brief Five independent, null-terminated strings owned by the caller.
 */
struct utsname {
    /**
     * @brief Operating system name.
     */
    char sysname[65];

    /**
     * @brief Node name on the local network.
     */
    char nodename[65];

    /**
     * @brief System release identifier.
     */
    char release[65];

    /**
     * @brief Version within this release.
     */
    char version[65];

    /**
     * @brief Machine type reported by this kernel.
     */
    char machine[65];
};

/**
 * @brief Reads the system and hardware identifiers in one call.
 * @param name Writable record that receives all five fields on success.
 * @return Zero on success or -1 with errno set on failure.
 */
MINIOS_POSIX_EXTERN int uname(struct utsname* name) MINIOS_POSIX_NOEXCEPT;

#endif
