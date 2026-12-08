/**
 * @file stdlib.h
 * @brief POSIX pseudoterminal allocation functions.
 */

#ifndef MINIOS_USER_STDLIB_H
#define MINIOS_USER_STDLIB_H

#include <stddef.h>

#include "user/include/features.h"

/**
 * @brief Opens a fresh pseudoterminal master.
 * @param flags File status flags such as O_RDWR and O_NOCTTY.
 * @return Master descriptor or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int posix_openpt(int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Verifies the master descriptor. Access to the slave is set on creation.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int grantpt(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unlocks a pseudoterminal slave so that it can be opened.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int unlockpt(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the pathname of the master descriptor's slave.
 * @param fd Master descriptor.
 * @param buffer Writable pathname buffer.
 * @param size Buffer bytes.
 * @return Zero or a positive errno value.
 */
MINIOS_POSIX_EXTERN int ptsname_r(int fd, char* buffer, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the slave pathname using storage valid until the next call.
 * @param fd Master descriptor.
 * @return Pathname or null with errno set.
 */
MINIOS_POSIX_EXTERN char* ptsname(int fd) MINIOS_POSIX_NOEXCEPT;

#endif
