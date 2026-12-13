/**
 * @file mount.h
 * @brief Native volume attachment and synchronous unmount.
 */

#ifndef MINIOS_USER_SYS_MOUNT_H
#define MINIOS_USER_SYS_MOUNT_H

#include "user/include/features.h"

MINIOS_POSIX_BEGIN
/**
 * @brief Mounts a fresh temporary tree or a file-backed volume.
 * @param source Closed regular file for minivol, ignored for tmpfs.
 * @param target Empty directory.
 * @param type Filesystem type, tmpfs or minivol.
 * @param flags Reserved, pass zero.
 * @param data Reserved, pass null.
 * @return Zero or minus one with errno set.
 */
int mount(
    const char*   source,
    const char*   target,
    const char*   type,
    unsigned long flags,
    const void*   data) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Syncs and detaches an idle volume.
 * @param target Mounted directory.
 * @param flags Reserved, pass zero.
 * @return Zero or minus one with errno set.
 */
int umount2(const char* target, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Detaches an idle volume with default flags.
 * @param target Mounted directory.
 * @return Zero or minus one with errno set.
 */
int umount(const char* target) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
