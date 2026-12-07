/**
 * @file mman.h
 * @brief POSIX anonymous mappings for user processes.
 */

#ifndef MINIOS_USER_SYS_MMAN_H
#define MINIOS_USER_SYS_MMAN_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void*)-1)

MINIOS_POSIX_BEGIN

/**
 * @brief Maps zero-filled memory in the calling process.
 * @param address Null to let the kernel choose the address.
 * @param length Positive length in bytes, rounded up to a page.
 * @param protection PROT_READ, optionally with PROT_WRITE.
 * @param flags MAP_PRIVATE | MAP_ANONYMOUS.
 * @param fd -1 for an anonymous mapping.
 * @param offset Zero for an anonymous mapping.
 * @return Mapping address or MAP_FAILED with errno set.
 */
void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unmaps anonymous pages.
 * @param address Page-aligned first page.
 * @param length Positive length in bytes, rounded up to a page.
 * @return Zero or -1 with errno set.
 */
int munmap(void* address, size_t length) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
