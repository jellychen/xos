/**
 * @file drive.cc
 * @brief Windows open dispositions, replace-on-save and delete-on-cleanup.
 */

#include "drive.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>

namespace XOS::Strata::Platform {
namespace {

/**
 * @brief Return an ordinary volume error to a native callback.
 * @param code Portable errno value.
 * @return Minus one.
 */
int Fail(int code) {
    errno = code;
    return -1;
}

/**
 * @brief Test the POSIX file type recorded in a Strata revision.
 * @param info Open or named revision.
 * @return True for directories.
 */
bool Folder(const Version& info) {
    return (info.mode_ & 0170000) == 0040000;
}

}

/**
 * @brief Apply create semantics and retain the opened identity across renames.
 * @param path Absolute UTF-8 volume path.
 * @param action NT open or overwrite policy.
 * @param writable Whether the request permits writing file data.
 * @param fileOnly Reject directories for this request.
 * @param directory Required directory on input, actual type on success.
 * @param existed Receives whether the name was already present on success.
 * @return Open descriptor or minus one with errno set.
 */
int Drive::Open(
    const std::string& path,
    Disposition        action,
    bool               writable,
    bool               fileOnly,
    bool&              directory,
    bool&              existed) {
    if ((directory && fileOnly) || action > Disposition::OVERWRITE_IF) {
        return Fail(EINVAL);
    }

    std::lock_guard lock(names_);
    Version         info;
    existed = volume_.Stat(path, info) == 0;
    if (!existed && errno != ENOENT) {
        return -1;
    }
    if (!existed && (action == Disposition::OPEN || action == Disposition::OVERWRITE)) {
        return Fail(ENOENT);
    }
    if (existed && action == Disposition::CREATE) {
        return Fail(EEXIST);
    }
    if (existed && directory && !Folder(info)) {
        return Fail(ENOTDIR);
    }

    const bool replace = action == Disposition::OVERWRITE || action == Disposition::OVERWRITE_IF ||
                         action == Disposition::SUPERSEDE;
    if (directory || (existed && Folder(info))) {
        if (fileOnly || replace) {
            return Fail(EISDIR);
        }
        if (!existed && volume_.Mkdir(path) < 0) {
            return -1;
        }

        directory = true;
        return volume_.Open(path, O_RDONLY);
    }
    if (replace && !writable) {
        return Fail(EACCES);
    }

    /*
     * Positioned Pwrite ignores O_APPEND in Strata. Write uses it to take the
     * current EOF atomically, including across concurrent handles.
     */
    int flags = writable ? O_RDWR | O_APPEND : O_RDONLY;
    if (!existed) {
        flags |= O_CREAT | O_EXCL;
    } else if (replace) {
        flags |= O_TRUNC;
    }
    return volume_.Open(path, flags);
}

/**
 * @brief Write at an explicit offset, at EOF, or within a memory-mapped range.
 * @param fd Live Strata descriptor.
 * @param data Bytes supplied by the driver.
 * @param count Requested byte count.
 * @param offset Starting file offset, ignored for append.
 * @param append Use the current EOF under the engine lock.
 * @param paging Clip writes to the current logical length.
 * @return Bytes written or minus one with errno set.
 */
std::int64_t Drive::Write(
    int          fd,
    const void*  data,
    std::size_t  count,
    std::int64_t offset,
    bool         append,
    bool         paging) {
    if (append) {
        return paging ? Fail(EINVAL) : volume_.Write(fd, data, count);
    }
    if (offset < 0) {
        return Fail(EINVAL);
    }
    if (!paging) {
        return volume_.Pwrite(fd, data, count, offset);
    }

    /*
     * A late cache-manager write must not undo an intervening EOF shrink.
     */
    std::lock_guard lock(names_);
    Version         info;
    if (volume_.Fstat(fd, info) < 0) {
        return -1;
    }
    if (offset >= info.size_) {
        return 0;
    }
    return volume_.Pwrite(fd, data, std::min<std::uint64_t>(count, info.size_ - offset), offset);
}

/**
 * @brief Set EOF or shrink an allocation without extending logical data on reservation.
 * @param fd Live Strata descriptor.
 * @param bytes Requested length in bytes.
 * @param allocation True for an allocation hint and false for an explicit EOF change.
 * @return Zero on success or minus one with errno set.
 */
int Drive::Resize(int fd, std::int64_t bytes, bool allocation) {
    if (bytes < 0) {
        return Fail(EINVAL);
    }
    std::lock_guard lock(names_);
    if (allocation) {
        Version info;
        if (volume_.Fstat(fd, info) < 0) {
            return -1;
        }
        if (bytes >= info.size_) {
            return 0;
        }
    }
    return volume_.Ftruncate(fd, bytes);
}

/**
 * @brief Move a still-linked object to a new path, optionally replacing a file.
 * @param fd Source descriptor, never a stale path from a prior open.
 * @param destination Absolute UTF-8 destination.
 * @param replace Permit atomic replacement of an existing regular file.
 * @return Zero on success or minus one with errno set.
 */
int Drive::Move(int fd, const std::string& destination, bool replace) {
    std::lock_guard lock(names_);
    std::string     path;
    if (volume_.Path(fd, path) < 0) {
        return -1;
    }
    if (path == destination) {
        return 0;
    }

    Version existing;
    if (volume_.Stat(destination, existing) == 0) {
        if (!replace || Folder(existing)) {
            return Fail(EEXIST);
        }
    } else if (errno != ENOENT) {
        return -1;
    }
    return volume_.Rename(path, destination);
}

/**
 * @brief Validate a pending delete or execute it at cleanup.
 * @param fd Descriptor retained through cleanup and late paging requests.
 * @param directory True for a directory request.
 * @param commit Perform deletion only during cleanup.
 * @return Zero on success or minus one with errno set.
 */
int Drive::Remove(int fd, bool directory, bool commit) {
    std::lock_guard lock(names_);
    std::string     path;
    if (volume_.Path(fd, path) < 0) {
        /*
         * A replaced file has no current name. Its old name may already
         * refer to a new document that must survive this handle's cleanup.
         */
        return commit && errno == ENOENT ? 0 : -1;
    }
    if (path == "/") {
        return Fail(EACCES);
    }

    Version info;
    if (volume_.Fstat(fd, info) < 0) {
        return -1;
    }
    if (directory != Folder(info)) {
        return Fail(directory ? ENOTDIR : EISDIR);
    }
    if (commit) {
        return directory ? volume_.Rmdir(path) : volume_.Unlink(path);
    }
    if (directory) {
        std::vector<std::string> names;
        if (volume_.Readdir(path, names) < 0) {
            return -1;
        }
        if (!names.empty()) {
            return Fail(ENOTEMPTY);
        }
    }
    return 0;
}

/**
 * @brief Remember the first failure in a driver callback with no return value.
 * @param error Nonzero errno from cleanup or close.
 */
void Drive::Record(int error) noexcept {
    int expected = 0;
    error_.compare_exchange_strong(expected, error, std::memory_order_relaxed);
}

/**
 * @brief Keep file flushes local to the owning workspace, including after rename.
 * @param fd Mount file descriptor, or -1 to synchronize all sessions before detach.
 * @return Zero on success or minus one with errno set.
 */
int Drive::Flush(int fd) {
    const int result = fd == -1 ? volume_.Flush() : volume_.Fsync(fd);
    if (result < 0) {
        return -1;
    }
    const auto error = error_.load(std::memory_order_relaxed);
    return error ? Fail(error) : 0;
}

}
