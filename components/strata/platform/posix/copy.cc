/**
 * @file copy.cc
 * @brief Exclusive POSIX creation for historical file exports.
 */

#include "../storage.h"

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace XOS::Strata::Platform {

/**
 * @brief Flush a complete private export before making its final name visible.
 * @param file Borrowed writable stream which remains open after this call.
 * @return Zero or positive errno for a failed flush or durability barrier.
 */
int SyncCopy(std::FILE* file) {
    if (std::fflush(file)) {
        return errno ? errno : EIO;
    }
    int result;
    do {
        result = fsync(fileno(file));
    } while (result < 0 && errno == EINTR);
    return result ? errno : 0;
}

/**
 * @brief Exclusively create an output file for a historical export.
 * @param path New host path supplied by the caller.
 * @return Owned binary file stream or null with errno set.
 */
std::FILE* OpenCopy(const std::filesystem::path& path) {
    int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) {
        return nullptr;
    }
    auto* stream = fdopen(fd, "wb");
    if (!stream) {
        int error = errno;
        close(fd);
        unlink(path.c_str());
        errno = error;
    }
    return stream;
}

}
