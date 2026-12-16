/**
 * @file posix.cc
 * @brief Translate session-relative operations to volume primitives.
 */

#include "posix.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <string_view>
#include <utility>

namespace XOS::Strata {

/**
 * @brief Borrow a volume and begin in its root directory.
 * @param volume Attached volume which must outlive this session.
 */
Posix::Posix(Volume& volume) noexcept : volume_(volume) {
}

/**
 * @brief Close the last reference to each private file description.
 */
Posix::~Posix() {
    while (!files_.empty()) {
        auto fd = files_.begin()->first;
        if (Close(fd) < 0) {
            /*
             * Destruction cannot retry pending I/O indefinitely. The borrowed
             * volume keeps the failed run available for an explicit Flush.
             */
            files_.erase(fd);
        }
    }
    if (cwd_ >= 0) {
        (void)volume_.Close(cwd_);
    }
}

/**
 * @brief Open relative to the working directory.
 * @param path Absolute or session-relative path.
 * @param flags POSIX open flags.
 * @param mode Requested permission bits.
 * @return Session descriptor or minus one with errno.
 */
int Posix::Open(const std::string& path, int flags, int mode) {
    return OpenAt(kWorkingDirectory, path, flags, mode);
}

/**
 * @brief Open under a directory after applying the session creation mask.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param flags POSIX open flags.
 * @param mode Requested permission bits.
 * @return Session descriptor or minus one with errno.
 */
int Posix::OpenAt(int dir, const std::string& path, int flags, int mode) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(dir, path, name) < 0) {
        return -1;
    }
    int index = Free();
    if (index < 0) {
        return -1;
    }
    int handle = volume_.Open(name, flags, mode & ~mask_);
    if (handle < 0) {
        return -1;
    }
    files_.emplace(index, handle);
    return index;
}

/**
 * @brief Release one reference to an open file description.
 * @param fd Private session descriptor.
 * @return Zero on success or minus one with errno.
 */
int Posix::Close(int fd) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    for (const auto& [key, value] : files_) {
        if (key != fd && value == handle) {
            files_.erase(fd);
            return 0;
        }
    }

    /*
     * A failed final drain leaves the description open for an explicit retry.
     */
    if (volume_.Close(handle) < 0) {
        return -1;
    }
    files_.erase(fd);
    return 0;
}

/**
 * @brief Duplicate a descriptor while sharing its file offset.
 * @param fd Private session descriptor.
 * @return Lowest available descriptor or minus one with errno.
 */
int Posix::Dup(int fd) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    int index = Free();
    if (index >= 0) {
        files_.emplace(index, handle);
    }
    return index;
}

/**
 * @brief Atomically replace another descriptor in the session.
 * @param fd Private session descriptor.
 * @param target Destination session descriptor.
 * @return Destination descriptor or minus one with errno.
 */
int Posix::Dup2(int fd, int target) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0 || target < 0) {
        errno = EBADF;
        return -1;
    }
    if (target == fd) {
        return target;
    }
    if (files_.contains(target) && Close(target) < 0) {
        return -1;
    }
    files_.emplace(target, handle);
    return target;
}

/**
 * @brief Pin a directory description so subsequent relative paths follow renames.
 * @param path Absolute or session-relative path.
 * @return Zero on success or minus one with errno.
 */
int Posix::Chdir(const std::string& path) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(kWorkingDirectory, path, name) < 0 || Directory(name) < 0) {
        return -1;
    }
    int handle = volume_.Open(name, O_RDONLY);
    if (handle < 0) {
        return -1;
    }
    if (cwd_ >= 0) {
        (void)volume_.Close(cwd_);
    }
    cwd_ = handle;
    return 0;
}

/**
 * @brief Resolve the current working directory, including ancestor moves.
 * @param path Receives the current absolute path.
 * @return Zero on success or minus one with errno.
 */
int Posix::Getcwd(std::string& path) const {
    std::lock_guard guard(mutex_);
    if (cwd_ < 0) {
        path = "/";
        return 0;
    }
    return volume_.Path(cwd_, path);
}

/**
 * @brief Change the permission mask for subsequent creations.
 * @param mask Permission bits to suppress.
 * @return Previous mask.
 */
int Posix::Umask(int mask) {
    std::lock_guard guard(mutex_);
    return std::exchange(mask_, mask & 0777);
}

/**
 * @brief Remove a file or an empty directory.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param directory Select directory removal.
 * @return Zero on success or minus one with errno.
 */
int Posix::UnlinkAt(int dir, const std::string& path, bool directory) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(dir, path, name) < 0) {
        return -1;
    }
    return directory ? volume_.Rmdir(name) : volume_.Unlink(name);
}

/**
 * @brief Move a name between two directories.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param targetDir Destination directory descriptor.
 * @param destination Target name.
 * @return Zero on success or minus one with errno.
 */
int Posix::RenameAt(
    int                dir,
    const std::string& path,
    int                targetDir,
    const std::string& destination) {
    std::lock_guard guard(mutex_);
    std::string     name, target;
    if (Resolve(dir, path, name) < 0 || Resolve(targetDir, destination, target) < 0) {
        return -1;
    }
    return volume_.Rename(name, target);
}

/**
 * @brief Read and advance the shared offset.
 * @param fd Private session descriptor.
 * @param data Writable output buffer.
 * @param size Requested bytes.
 * @return Byte count or position, or minus one with errno.
 */
std::int64_t Posix::Read(int fd, void* data, std::size_t size) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Read(handle, data, size);
}

/**
 * @brief Write and advance the shared offset.
 * @param fd Private session descriptor.
 * @param data Borrowed input buffer.
 * @param size Input size in bytes.
 * @return Byte count or position, or minus one with errno.
 */
std::int64_t Posix::Write(int fd, const void* data, std::size_t size) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Write(handle, data, size);
}

/**
 * @brief Read without advancing the shared offset.
 * @param fd Private session descriptor.
 * @param data Writable output buffer.
 * @param size Requested bytes.
 * @param offset Absolute byte position.
 * @return Byte count or position, or minus one with errno.
 */
std::int64_t Posix::Pread(int fd, void* data, std::size_t size, std::int64_t offset) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Pread(handle, data, size, offset);
}

/**
 * @brief Write without advancing the shared offset.
 * @param fd Private session descriptor.
 * @param data Borrowed input buffer.
 * @param size Input size in bytes.
 * @param offset Absolute byte position.
 * @return Byte count or position, or minus one with errno.
 */
std::int64_t Posix::Pwrite(int fd, const void* data, std::size_t size, std::int64_t offset) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Pwrite(handle, data, size, offset);
}

/**
 * @brief Reposition the shared offset.
 * @param fd Private session descriptor.
 * @param offset Signed displacement.
 * @param origin SEEK_SET, SEEK_CUR or SEEK_END.
 * @return Byte count or position, or minus one with errno.
 */
std::int64_t Posix::Lseek(int fd, std::int64_t offset, int origin) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Lseek(handle, offset, origin);
}

/**
 * @brief Flush the backing file.
 * @param fd Private session descriptor.
 * @return Zero on success or minus one with errno.
 */
int Posix::Fsync(int fd) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Fsync(handle);
}

/**
 * @brief Read metadata through a descriptor.
 * @param fd Private session descriptor.
 * @param info Receives inode metadata.
 * @return Zero on success or minus one with errno.
 */
int Posix::Fstat(int fd, Version& info) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Fstat(handle, info);
}

/**
 * @brief Resize a writable description.
 * @param fd Private session descriptor.
 * @param size New size in bytes.
 * @return Zero on success or minus one with errno.
 */
int Posix::Ftruncate(int fd, std::int64_t size) {
    std::lock_guard guard(mutex_);
    int             handle = Handle(fd);
    if (handle < 0) {
        return -1;
    }
    return volume_.Ftruncate(handle, size);
}

/**
 * @brief Create a directory under a directory descriptor.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param mode Requested permissions.
 * @return Zero on success or minus one with errno.
 */
int Posix::MkdirAt(int dir, const std::string& path, int mode) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(dir, path, name) < 0) {
        return -1;
    }
    return volume_.Mkdir(name, mode & ~mask_);
}

/**
 * @brief Resolve metadata under a directory descriptor.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param info Receives inode metadata.
 * @return Zero on success or minus one with errno.
 */
int Posix::FstatAt(int dir, const std::string& path, Version& info) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(dir, path, name) < 0) {
        return -1;
    }
    return volume_.Stat(name, info);
}

/**
 * @brief Publish new permission bits.
 * @param path Absolute or session-relative path.
 * @param mode New permission bits.
 * @return Zero on success or minus one with errno.
 */
int Posix::Chmod(const std::string& path, int mode) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(kWorkingDirectory, path, name) < 0) {
        return -1;
    }
    return volume_.Chmod(name, mode);
}

/**
 * @brief Resize a regular file by name.
 * @param path Absolute or session-relative path.
 * @param size New size in bytes.
 * @return Zero on success or minus one with errno.
 */
int Posix::Truncate(const std::string& path, std::int64_t size) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(kWorkingDirectory, path, name) < 0) {
        return -1;
    }
    return volume_.Truncate(name, size);
}

/**
 * @brief Read a directory listing.
 * @param path Absolute or session-relative path.
 * @param names Receives basenames in lexical order.
 * @return Zero on success or minus one with errno.
 */
int Posix::Readdir(const std::string& path, std::vector<std::string>& names) {
    std::lock_guard guard(mutex_);
    std::string     name;
    if (Resolve(kWorkingDirectory, path, name) < 0) {
        return -1;
    }
    return volume_.Readdir(name, names);
}

/**
 * @brief Translate one private descriptor under the session mutex.
 * @param fd Private session descriptor.
 * @return Borrowed volume handle or minus one with errno.
 */
int Posix::Handle(int fd) const {
    auto it = files_.find(fd);
    if (it == files_.end()) {
        errno = EBADF;
        return -1;
    }
    return it->second;
}

/**
 * @brief Find the first available descriptor in sorted order.
 * @return Free descriptor number or minus one with errno.
 */
int Posix::Free() const {
    int index = 0;
    for (const auto& entry : files_) {
        if (entry.first != index) {
            break;
        }
        if (index == INT_MAX) {
            errno = EMFILE;
            return -1;
        }
        ++index;
    }
    return index;
}

/**
 * @brief Reject missing or non-directory intermediate components.
 * @param name Absolute canonical path.
 * @return Zero on success or minus one with errno.
 */
int Posix::Directory(const std::string& name) const {
    Version info;
    if (volume_.Stat(name, info) < 0) {
        return -1;
    }
    if ((info.mode_ & 0170000) != 0040000) {
        errno = ENOTDIR;
        return -1;
    }
    return 0;
}

/**
 * @brief Resolve dot components without escaping the volume root.
 * @param dir Directory descriptor or kWorkingDirectory.
 * @param path Absolute or session-relative path.
 * @param name Receives an absolute path.
 * @return Zero on success or minus one with errno.
 */
int Posix::Resolve(int dir, const std::string& path, std::string& name) const {
    if (path.empty()) {
        errno = ENOENT;
        return -1;
    }
    if (path.size() > 4096) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (path.front() == '/') {
        name = "/";
    } else if (dir == kWorkingDirectory) {
        if (Getcwd(name) < 0) {
            return -1;
        }
    } else {
        auto fd = Handle(dir);
        if (fd < 0 || volume_.Path(fd, name) < 0 || Directory(name) < 0) {
            return -1;
        }
    }

    /*
     * Validate every traversed component before simplifying a parent step.
     */
    std::string_view rest = path;
    while (!rest.empty()) {
        auto end  = rest.find('/');
        auto part = rest.substr(0, end);
        if (part == "..") {
            if (name != "/") {
                name.resize(std::max<std::size_t>(1, name.rfind('/')));
            }
        } else if (!part.empty() && part != ".") {
            if (name != "/") {
                name.push_back('/');
            }
            name.append(part);
        }
        if (end == rest.npos) {
            break;
        }
        if (!part.empty() && Directory(name) < 0) {
            return -1;
        }
        rest.remove_prefix(end + 1);
    }
    return 0;
}

}
