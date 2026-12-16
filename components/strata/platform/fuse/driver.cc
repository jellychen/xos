/**
 * @file driver.cc
 * @brief Shared high-level FUSE 2 and 3 callbacks over private Strata descriptors.
 */

#include "../platform.h"

#include "../session.h"
#include "../mount-tree.h"
#ifdef STRATA_MACOS_MOUNT
#include "../macos/fskit.h"
#include "../macos/mac-fuse.h"
#endif

#include <cerrno>
#include <climits>
#include <cstring>
#include <fcntl.h>
#include <fuse.h>

namespace XOS::Strata::Platform {

namespace {
#ifdef _WIN32
using Attributes = struct fuse_stat;
using Offset     = fuse_off_t;
using Mode       = fuse_mode_t;
#else
using Attributes = struct stat;
using Offset     = off_t;
using Mode       = mode_t;
#endif

/**
 * @brief Query the current request through the active driver ABI.
 * @return Driver-owned request context.
 */
fuse_context* Context() noexcept {
#ifdef STRATA_MACOS_MOUNT
    return MacFuse::Library().context_();
#else
    return fuse_get_context();
#endif
}

/**
 * @brief Borrow the volume serving the current FUSE callback.
 * @return Volume borrowed for the current callback.
 */
MountTree& Current() {
    return *static_cast<MountTree*>(Context()->private_data);
}

/**
 * @brief Translate a POSIX call result into the FUSE negative-error convention.
 * @param result Nonnegative result or minus one with errno set.
 * @return Nonnegative driver result or negative errno.
 */
int Result(std::int64_t result) {
    return result < 0 ? -errno : static_cast<int>(result);
}

/**
 * @brief Populate native attributes from the descriptor or current path.
 * @param path Absolute path within the volume.
 * @param attributes Receives the native file status.
 * @param handle Optional open description, null for a path lookup.
 * @return Nonnegative driver result or negative errno.
 */
int Describe(const char* path, Attributes* attributes, fuse_file_info* handle) {
    Version info;
    int     result =
        handle ? Current().Fstat(static_cast<int>(handle->fh), info) : Current().Stat(path, info);
    if (result < 0) {
        return -errno;
    }
    *attributes          = {};
    attributes->st_mode  = info.mode_;
    attributes->st_size  = info.size_;
    attributes->st_nlink = (info.mode_ & 0040000) ? 2 : 1;
    attributes->st_mtime = info.time_ / 1000000;
    attributes->st_ctime = attributes->st_atime = attributes->st_mtime;
    attributes->st_uid                          = Context()->uid;
    attributes->st_gid                          = Context()->gid;

    return 0;
}

/**
 * @brief Associate a Strata descriptor with a FUSE open request.
 * @param path Absolute path within the volume.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int OpenFile(const char* path, fuse_file_info* handle) {
    /*
     * Keep private descriptor numbers inside the driver handle.
     */
    auto fd = Current().Open(path, handle->flags);
    if (fd < 0) {
        return -errno;
    }

    handle->fh = fd;
    return 0;
}

/**
 * @brief Create a regular file and return its private handle via FUSE.
 * @param path Absolute path within the volume.
 * @param mode Requested Unix permissions in the low nine bits.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int CreateFile(const char* path, Mode mode, fuse_file_info* handle) {
    /*
     * Keep private descriptor numbers inside the driver handle.
     */
    auto fd = Current().Open(path, handle->flags | O_CREAT, mode);
    if (fd < 0) {
        return -errno;
    }

    handle->fh = fd;
    return 0;
}
#if FUSE_USE_VERSION >= 30
#define STRATA_DIRECTORY_FLAGS , [[maybe_unused]] enum fuse_readdir_flags flags
#else
#define STRATA_DIRECTORY_FLAGS
#endif

/**
 * @brief Emit directory entries starting at the supplied continuation offset.
 * @param path Absolute path within the volume.
 * @param buffer Opaque result buffer passed through to fill.
 * @param fill FUSE directory entry callback.
 * @param offset Directory cookie supplied by the preceding fill call.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int List(
    const char*                             path,
    void*                                   buffer,
    fuse_fill_dir_t                         fill,
    Offset                                  offset,
    [[maybe_unused]] fuse_file_info* handle STRATA_DIRECTORY_FLAGS) {
    std::vector<std::string> names;
    if (Current().Readdir(path, names) < 0) {
        return -errno;
    }

    if (offset < 0) {
        return -EINVAL;
    }

    for (std::size_t i = offset; i < names.size() + 2; ++i) {
        /*
         * The next cookie resumes immediately after this name.
         */
        auto entry = i == 0 ? "." : i == 1 ? ".." : names[i - 2].c_str();
#if FUSE_USE_VERSION >= 30
        if (fill(buffer, entry, nullptr, i + 1, static_cast<fuse_fill_dir_flags>(0))) {
            break;
        }
#else
        if (fill(buffer, entry, nullptr, i + 1)) {
            break;
        }
#endif
    }

    return 0;
}

#undef STRATA_DIRECTORY_FLAGS

/**
 * @brief Transfer bytes at the driver offset without advancing the private cursor.
 * @param path Absolute path within the volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int Read(
    [[maybe_unused]] const char* path,
    char*                        buffer,
    std::size_t                  count,
    Offset                       offset,
    fuse_file_info*              handle) {
    if (count > INT_MAX) {
        return -EOVERFLOW;
    }

    return Result(Current().Pread(static_cast<int>(handle->fh), buffer, count, offset));
}

/**
 * @brief Transfer bytes at the driver offset without advancing the private cursor.
 * @param path Absolute path within the volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int Write(
    [[maybe_unused]] const char* path,
    const char*                  buffer,
    std::size_t                  count,
    Offset                       offset,
    fuse_file_info*              handle) {
    if (count > INT_MAX) {
        return -EOVERFLOW;
    }

    return Result(Current().Pwrite(static_cast<int>(handle->fh), buffer, count, offset));
}

/**
 * @brief Drop the descriptor associated with the closing driver handle.
 * @param path Absolute path within the volume.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int Release([[maybe_unused]] const char* path, fuse_file_info* handle) {
    return Result(Current().Close(static_cast<int>(handle->fh)));
}

/**
 * @brief Report deferred workspace errors at close while the driver can still return them.
 * @param path Absolute path within the volume.
 * @param handle Borrowed FUSE description, kept alive until release.
 * @return Zero on success or a negative errno for a failed merge.
 */
int PublishWrites([[maybe_unused]] const char* path, [[maybe_unused]] fuse_file_info* handle) {
    return Result(Current().Flush());
}

/**
 * @brief Wait for the current descriptor's persisted state.
 * @param path Absolute path within the volume.
 * @param dataOnly Driver hint. Both data and metadata are flushed.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int Flush(
    [[maybe_unused]] const char* path,
    [[maybe_unused]] int         dataOnly,
    fuse_file_info*              handle) {
    return Result(Current().Fsync(static_cast<int>(handle->fh)));
}

/**
 * @brief Create one directory under an existing parent.
 * @param path Absolute path within the volume.
 * @param mode Requested Unix permissions in the low nine bits.
 * @return Nonnegative driver result or negative errno.
 */
int Mkdir(const char* path, Mode mode) {
    return Result(Current().Mkdir(path, mode));
}

/**
 * @brief Remove an empty non-root directory.
 * @param path Absolute path within the volume.
 * @return Nonnegative driver result or negative errno.
 */
int Rmdir(const char* path) {
    return Result(Current().Rmdir(path));
}

/**
 * @brief Publish a deletion while retaining live descriptors and historical versions.
 * @param path Absolute path within the volume.
 * @return Nonnegative driver result or negative errno.
 */
int Unlink(const char* path) {
    return Result(Current().Unlink(path));
}
#if FUSE_USE_VERSION >= 30

/**
 * @brief Move a file or subtree atomically and preserve open descriptions.
 * @param path Absolute path within the volume.
 * @param destination Absolute replacement path.
 * @param flags Driver rename flags. Only zero is supported.
 * @return Nonnegative driver result or negative errno.
 */
int Rename(const char* path, const char* destination, unsigned flags) {
    if (flags) {
        return -ENOTSUP;
    }

    return Result(Current().Rename(path, destination));
}

/**
 * @brief Truncate shared maps safely and preserve sparse zero extension.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @param handle Optional open description, null for a path lookup.
 * @return Nonnegative driver result or negative errno.
 */
int Resize(const char* path, Offset size, fuse_file_info* handle) {
    return Result(
        handle ? Current().Ftruncate(static_cast<int>(handle->fh), size)
               : Current().Truncate(path, size));
}
#else

/**
 * @brief Move a file or subtree atomically and preserve open descriptions.
 * @param path Absolute path within the volume.
 * @param destination Absolute replacement path.
 * @return Nonnegative driver result or negative errno.
 */
int Rename(const char* path, const char* destination) {
    return Result(Current().Rename(path, destination));
}

/**
 * @brief Truncate shared maps safely and preserve sparse zero extension.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @return Nonnegative driver result or negative errno.
 */
int Resize(const char* path, Offset size) {
    return Result(Current().Truncate(path, size));
}

/**
 * @brief Resize an open file through the FUSE 2 descriptor callback.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @param handle Borrowed FUSE file description.
 * @return Nonnegative driver result or negative errno.
 */
int TruncateFile([[maybe_unused]] const char* path, Offset size, fuse_file_info* handle) {
    return Result(Current().Ftruncate(static_cast<int>(handle->fh), size));
}

/**
 * @brief Read current metadata for a live path.
 * @param path Absolute path within the volume.
 * @param attributes Receives the native file status.
 * @return Nonnegative driver result or negative errno.
 */
int Stat(const char* path, Attributes* attributes) {
    return Describe(path, attributes, nullptr);
}
#endif

/**
 * @brief Build the callback table for the selected FUSE API.
 * @return Driver operation table by value.
 */
fuse_operations Operations() {
    /*
     * Use the selected ABI and leave unimplemented extensions unset.
     */
    fuse_operations ops{};
#if FUSE_USE_VERSION >= 30
    ops.getattr = Describe;
#else
    ops.getattr   = Stat;
    ops.fgetattr  = Describe;
    ops.ftruncate = TruncateFile;
#endif

    ops.open     = OpenFile;
    ops.create   = CreateFile;
    ops.release  = Release;
    ops.readdir  = List;
    ops.mkdir    = Mkdir;
    ops.rmdir    = Rmdir;
    ops.unlink   = Unlink;
    ops.rename   = Rename;
    ops.read     = Read;
    ops.write    = Write;
    ops.truncate = Resize;
    ops.flush    = PublishWrites;
    ops.fsync    = Flush;
    return ops;
}

}

/**
 * @brief Serve the volume on the calling thread until unmounted or a driver error occurs.
 * @param session Driver registration owned by the platform session.
 * @param volume Volume kept alive until the mount loop exits.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 * @details Keep the volume alive and use another thread to call StopDriver.
 */
#ifdef STRATA_MACOS_MOUNT
int MountFsKit(Session& session, MountTree& volume, const std::string& target) {
    const auto& bridge = MacFuse::Library();
    if (!bridge.mount_) {
        errno = ENOTSUP;
        return -1;
    }
    const auto fuse_mount         = bridge.mount_;
    const auto fuse_new           = bridge.create_;
    const auto fuse_loop          = bridge.loop_;
    const auto fuse_unmount       = bridge.unmount_;
    const auto fuse_destroy       = bridge.destroy_;
    const auto fuse_opt_free_args = bridge.free_;
#else
int RunDriver(Session& session, MountTree& volume, const std::string& target) {
#endif
    /*
     * Reserve the mount registration through startup, then release it for the blocking loop.
     */
    std::unique_lock lock(session.mutex_);
    if (session.driver_ || !session.target_.empty()) {
        errno = EBUSY;
        return -1;
    }

    if (target.empty() || target.find('\0') != target.npos) {
        errno = EINVAL;
        return -1;
    }

    if (!Capabilities().drive_ && target.front() != '/') {
        errno = ENOTSUP;
        return -1;
    }

    session.target_ = target;

    /*
     * Use the selected ABI and leave unimplemented extensions unset.
     */
    auto ops = Operations();

    /*
     * Supply a private argument vector without inheriting process command-line options.
     */
    char name[] = "strata";
#ifdef STRATA_MACOS_MOUNT
    char      option[]  = "-o";
    char      backend[] = "backend=fskit";
    char      hidden[]  = "backend=fskit,nobrowse";
    char*     argv[]    = {name, option, session.hidden_ ? hidden : backend, nullptr};
    fuse_args args      = FUSE_ARGS_INIT(3, argv);
#else
    char*     argv[] = {name, nullptr};
    fuse_args args   = FUSE_ARGS_INIT(1, argv);
#endif
#if FUSE_USE_VERSION >= 30
    /*
     * Keep the driver alive until the loop and all callback invocations have ended.
     */
    auto driver = fuse_new(&args, &ops, sizeof(ops), &volume);
    if (driver && fuse_mount(driver, target.c_str()) != 0) {
        fuse_destroy(driver);
        driver = nullptr;
    }
#else
    /*
     * FUSE 2 requires a separately mounted communication channel.
     */
    errno        = 0;
    auto channel = fuse_mount(target.c_str(), &args);

    /*
     * Keep the driver alive until the loop and all callback invocations have ended.
     */
    auto driver = channel ? fuse_new(channel, &args, &ops, sizeof(ops), &volume) : nullptr;
    if (channel && !driver) {
        const int error = errno;
        fuse_unmount(target.c_str(), channel);
        errno = error;
    }
#endif

    /*
     * Argument cleanup must not replace the driver's startup error.
     */
    const int startupError = errno;
    fuse_opt_free_args(&args);

    if (!driver) {
        session.target_.clear();
        errno = startupError ? startupError : ENOTSUP;
        return -1;
    }

    session.Publish(driver);
    lock.unlock();
    int result = fuse_loop(driver);
    lock.lock();
    session.driver_ = nullptr;
    session.target_.clear();
#if FUSE_USE_VERSION >= 30
    fuse_unmount(driver);
#else
    fuse_unmount(target.c_str(), channel);
#endif

    fuse_destroy(driver);

    if (result < 0) {
        errno = EIO;
        return -1;
    }

    return 0;
}

}
