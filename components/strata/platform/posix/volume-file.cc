/**
 * @file volume-file.cc
 * @brief Exclusive POSIX volume I/O for the standalone LOG backend.
 */

#include "../volume-file.h"

#include <cerrno>
#include <string>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Exclude concurrent volume owners without process-wide lock lifetimes.
 * @param fd New read-write descriptor for the main file.
 * @return Zero or a positive errno. A competing owner always reports EBUSY.
 */
int Lock(int fd) noexcept {
    int result;
    do {
#ifdef F_OFD_SETLK
        /*
         * Cover the same pending, reserved and shared bytes as the embedded VFS.
         * Closing a failed second open must never release the first owner's lock.
         */
        struct flock range{};
        range.l_type   = F_WRLCK;
        range.l_whence = SEEK_SET;
        range.l_start  = 0x40000000;
        range.l_len    = 512;
        result         = fcntl(fd, F_OFD_SETLK, &range);
#else
        result = flock(fd, LOCK_EX | LOCK_NB);
#endif
    } while (result < 0 && errno == EINTR);
    if (result == 0) {
        return 0;
    }
    return errno == EACCES || errno == EAGAIN || errno == EWOULDBLOCK ? EBUSY : errno;
}

/**
 * @brief Keep a newly created volume reachable after a successful file barrier.
 * @param path Absolute path of the newly created file.
 * @return Zero when its parent directory was synchronized, otherwise a positive errno.
 */
int SyncParent(const char* path) {
    std::string parent(path);
    const auto  slash = parent.rfind('/');
    if (slash == std::string::npos) {
        parent = ".";
    } else {
        parent.resize(slash ? slash : 1);
    }
    const int fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return errno;
    }
    int result;
    do {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    const int error = result ? errno : 0;
    close(fd);
    return error;
}

}

/**
 * @brief Acquire the host lock before any root or payload inspection.
 * @param path Absolute UTF-8 host path.
 * @param create Allow a missing file to be created only for ordinary engine opens.
 * @return Zero or a positive errno, with no descriptor retained on failure.
 */
int VolumeFile::Open(const char* path, bool create) noexcept {
    constexpr int kFlags  = O_RDWR | O_CLOEXEC;
    int           fd      = create ? open(path, kFlags | O_CREAT | O_EXCL, 0600) : -1;
    const bool    created = fd >= 0;
    if (!create || (!created && errno == EEXIST)) {
        fd = open(path, kFlags);
    }
    if (fd < 0) {
        return errno;
    }
    struct stat info{};
    int         error = fstat(fd, &info) < 0 ? errno : 0;
    if (!error) {
        error = S_ISREG(info.st_mode) ? Lock(fd) : EINVAL;
    }
    if (!error && create && (created || !info.st_size)) {
        error = SyncParent(path);
    }
    if (error) {
        close(fd);
        return error;
    }
    handle_ = fd;
#ifdef __APPLE__
    extent_ = info.st_size;
#endif
    return 0;
}

/**
 * @brief Release all descriptor-scoped locks without retrying a consumed descriptor.
 * @return Zero or a positive errno.
 */
int VolumeFile::Close() noexcept {
    const int fd = static_cast<int>(handle_);
    handle_      = -1;
    return close(fd) ? errno : 0;
}

/**
 * @brief Complete a positional read unless EOF or an error intervenes.
 * @param output Destination buffer.
 * @param count Requested byte count.
 * @param offset Physical byte position.
 * @return Transferred bytes or a negative errno.
 */
int VolumeFile::Read(void* output, int count, std::int64_t offset) const noexcept {
    int done = 0;
    while (done < count) {
        const auto n = pread(
            static_cast<int>(handle_),
            static_cast<char*>(output) + done,
            count - done,
            offset + done);
        if (!n) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        done += static_cast<int>(n);
    }
    return done;
}

/**
 * @brief Complete partial writes without changing the logical file position.
 * @param input Source bytes.
 * @param count Required byte count.
 * @param offset Physical byte position.
 * @return Zero or a positive errno.
 */
int VolumeFile::Write(const void* input, int count, std::int64_t offset) const noexcept {
#ifdef __APPLE__
    /*
     * Establish the exact sparse EOF before extending a large file. Small
     * journal writes after a payload run can also leave a speculative tail.
     * The cache only skips checks for overwrites. Always confirm the real EOF
     * under the volume lock before a truncate so a stale hint cannot shrink it.
     */
    if (count > 0 && offset >= 0 && offset <= INT64_MAX - count) {
        const auto end = offset + count;
        if (end > extent_ && end >= (1LL << 20)) {
            const auto size = Size();
            if (size < 0) {
                return errno;
            }
            extent_ = size;
            if (size < end) {
                if (const auto error = Truncate(end)) {
                    return error;
                }
            }
        }
    }
#endif
    int done = 0;
    while (done < count) {
        const auto n = pwrite(
            static_cast<int>(handle_),
            static_cast<const char*>(input) + done,
            count - done,
            offset + done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return n ? errno : EIO;
        }
        done += static_cast<int>(n);
    }
    return 0;
}

/**
 * @brief Request the strongest available barrier and preserve any actual I/O failure.
 * @return Zero or a positive errno.
 */
int VolumeFile::Sync() const noexcept {
    const int fd = static_cast<int>(handle_);
    int       result;
#ifdef F_FULLFSYNC
    do {
        result = fcntl(fd, F_FULLFSYNC, 0);
    } while (result < 0 && errno == EINTR);
    if (!result || (errno != ENOTSUP && errno != EINVAL && errno != ENOTTY)) {
        return result ? errno : 0;
    }
#endif
    do {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    return result ? errno : 0;
}

/**
 * @brief Release bytes beyond both published streams.
 * @param length Physical end in bytes.
 * @return Zero or a positive errno.
 */
int VolumeFile::Truncate(std::int64_t length) const noexcept {
    int result;
    do {
        result = ftruncate(static_cast<int>(handle_), length);
    } while (result < 0 && errno == EINTR);
#ifdef __APPLE__
    if (!result) {
        extent_ = length;
    }
#endif
    return result ? errno : 0;
}

/**
 * @brief Inspect the locked descriptor without following the path again.
 * @return Current length in bytes or minus one on failure.
 */
std::int64_t VolumeFile::Size() const noexcept {
    struct stat info{};
    return fstat(static_cast<int>(handle_), &info) ? -1 : info.st_size;
}

}
