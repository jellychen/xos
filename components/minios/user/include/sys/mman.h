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
 * @brief Maps zero-filled memory or a private copy of a readable regular file.
 * @param address Null to let the kernel choose the address.
 * @param length Positive length in bytes, rounded up to a page.
 * @param protection PROT_READ, optionally with PROT_WRITE.
 * @param flags MAP_PRIVATE, with MAP_ANONYMOUS for anonymous pages.
 * @param fd Readable regular-file descriptor, or -1 for anonymous pages.
 * @param offset Nonnegative page-aligned file offset, or zero for anonymous pages.
 * @return Mapping address or MAP_FAILED with errno set.
 */
void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unmaps private pages.
 * @param address Page-aligned first page.
 * @param length Positive length in bytes, rounded up to a page.
 * @return Zero or -1 with errno set.
 */
int munmap(void* address, size_t length) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
