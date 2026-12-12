/**
 * @file posix-descriptor.h
 * @brief Shares atomic descriptor duplication between files, mappings, pipes and I/O watches.
 */

#ifndef COMMON_FILES_POSIX_DESCRIPTOR_H
#define COMMON_FILES_POSIX_DESCRIPTOR_H

#include <cerrno>
#include <fcntl.h>

namespace XOS::Common::Detail {

/**
 * @brief Duplicate a descriptor without an interval in which a child could inherit the copy.
 * @param descriptor Borrowed descriptor.
 * @param minimum Lowest allowed descriptor, normally zero or three to skip standard streams.
 * @return Owned descriptor or -1 with errno set, including EOPNOTSUPP without atomic duplication.
 */
[[nodiscard]] inline int DuplicateCloseOnExec(int descriptor, int minimum) noexcept {
#ifdef F_DUPFD_CLOEXEC
    int copy;
    do {
        copy = fcntl(descriptor, F_DUPFD_CLOEXEC, minimum);
    } while (copy < 0 && errno == EINTR);
    return copy;
#else
    static_cast<void>(descriptor);
    static_cast<void>(minimum);
    errno = EOPNOTSUPP;
    return -1;
#endif
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_FILES_POSIX_DESCRIPTOR_H
