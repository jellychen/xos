/**
 * @file mman.h
 * @brief POSIX shared memory and mappings for user processes.
 */

#ifndef MINIOS_USER_SYS_MMAN_H
#define MINIOS_USER_SYS_MMAN_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_EXEC 4
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_NORESERVE 0x4000
#define MAP_ANONYMOUS 0x20
#define MS_ASYNC 1
#define MS_INVALIDATE 2
#define MS_SYNC 4
#define MADV_NORMAL 0
#define MADV_WILLNEED 3
#define MADV_COLD 20
#define MADV_PAGEOUT 21
#define MAP_FAILED ((void*)-1)

MINIOS_POSIX_BEGIN

/**
 * @brief Opens or creates a named shared object with FD_CLOEXEC set.
 * @param name Single-component name beginning with a slash.
 * @param flags Read-only or read-write access and optional creation flags.
 * @param mode Permissions recorded if a new object is created.
 * @return Descriptor or minus one with errno set.
 */
int shm_open(const char* name, int flags, mode_t mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Detaches a name without invalidating existing descriptors or mappings.
 * @param name Single-component name beginning with a slash.
 * @return Zero or minus one with errno set.
 */
int shm_unlink(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Maps anonymous memory, named shared memory or a readable regular file.
 * @details Foreground targets eagerly allocate anonymous pages and support named objects.
 * Regular file mappings and deferred commitment require the full virtual memory backend.
 * @param address Null to let the kernel choose the address.
 * @param length Positive length in bytes, rounded up to a page.
 * @param protection PROT_READ, optionally with PROT_WRITE, or PROT_NONE for a hidden view.
 * @param flags MAP_PRIVATE or MAP_SHARED for anonymous pages. Private anonymous mappings
 * may use MAP_NORESERVE to defer physical allocation until a page is written.
 * MAP_SHARED on mutable files aliases the inode cache across opens and fork.
 * @param fd Readable object descriptor, or -1 for anonymous pages.
 * @param offset Nonnegative page-aligned file offset, or zero for anonymous pages.
 * @return Mapping address or MAP_FAILED with errno set.
 */
void* mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unmaps pages from the calling process.
 * @param address Page-aligned first page.
 * @param length Positive length in bytes, rounded up to a page.
 * @return Zero or -1 with errno set.
 */
int munmap(void* address, size_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Keeps the covered pages resident until unlock, unmap or image replacement.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
int mlock(const void* address, size_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the residency guarantee on each page touched by the range.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
int munlock(const void* address, size_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Hints at future usage or requests compressed eviction of private pages.
 */
int madvise(void* address, size_t length, int advice) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Updates permissions on a mapped interval. Simultaneous write and execute is rejected.
 */
int mprotect(void* address, size_t length, int protection) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Synchronizes shared pages and checks for locks before cache invalidation.
 * @param address Page-aligned beginning of the mapping.
 * @param length Number of bytes, rounded up to include the final page.
 * @param flags MS_SYNC or MS_ASYNC, optionally combined with MS_INVALIDATE.
 * @return Zero on success or -1 with errno set.
 */
int msync(void* address, size_t length, int flags) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
