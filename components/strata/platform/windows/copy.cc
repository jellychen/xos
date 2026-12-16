/**
 * @file copy.cc
 * @brief Exclusive Windows creation for historical file exports.
 */

#include "../storage.h"

#include <cerrno>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>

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
    return _commit(_fileno(file)) ? errno : 0;
}

/**
 * @brief Exclusively create an output file for a historical export.
 * @param path New host path supplied by the caller.
 * @return Owned binary file stream or null with errno set.
 */
std::FILE* OpenCopy(const std::filesystem::path& path) {
    int fd     = -1;
    int result = _wsopen_s(
        &fd,
        path.c_str(),
        _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY | _O_NOINHERIT,
        _SH_DENYRW,
        _S_IREAD | _S_IWRITE);
    if (result) {
        errno = result;
        return nullptr;
    }
    auto* stream = _fdopen(fd, "wb");
    if (!stream) {
        int error = errno;
        _close(fd);
        _wunlink(path.c_str());
        errno = error;
    }
    return stream;
}

}
