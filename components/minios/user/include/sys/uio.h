/**
 * @file uio.h
 * @brief POSIX scatter and gather transfers for the MiniOS native SDK.
 */

#ifndef MINIOS_USER_SYS_UIO_H
#define MINIOS_USER_SYS_UIO_H

#include "user/include/features.h"
#include "user/include/limits.h"
#include "user/include/sys/types.h"

/**
 * @brief One user buffer, laid out identically for the two AArch64 ABIs.
 */
struct iovec {
    /**
     * @brief Writable destination for readv or readable source for writev.
     */
    void* iov_base;

    /**
     * @brief Number of bytes to transfer, zero to skip this entry.
     */
    size_t iov_len;
};

MINIOS_POSIX_BEGIN

/**
 * @brief Scatters descriptor input in array order.
 * @param fd Input descriptor.
 * @param vectors Borrowed array of writable buffers.
 * @param count Number of entries, up to IOV_MAX.
 * @return Bytes received, zero at EOF, or -1 with errno set.
 */
ssize_t readv(int fd, const struct iovec* vectors, int count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Gathers output from consecutive entries in one system call.
 * @param fd Output descriptor.
 * @param vectors Borrowed array of readable buffers.
 * @param count Number of entries, up to IOV_MAX.
 * @return Bytes accepted or -1 with errno set.
 */
ssize_t writev(int fd, const struct iovec* vectors, int count) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
