/**
 * @file eventfd.h
 * @brief ABI-compatible 64-bit counter descriptors.
 */

#ifndef MINIOS_USER_SYS_EVENTFD_H
#define MINIOS_USER_SYS_EVENTFD_H
#include "user/include/features.h"

#include <stdint.h>

#define EFD_SEMAPHORE 1
#define EFD_NONBLOCK 0x800
#define EFD_CLOEXEC 0x80000
typedef uint64_t eventfd_t;

MINIOS_POSIX_BEGIN
/**
 * @brief Opens a counter or semaphore with the supplied initial value.
 */
int eventfd(unsigned initial, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads one 64-bit counter value.
 */
int eventfd_read(int fd, eventfd_t* value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Atomically adds to a counter.
 */
int eventfd_write(int fd, eventfd_t value) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
