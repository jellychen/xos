/**
 * @file file-posix.cc
 * @brief Implements regular-file operations on POSIX descriptors.
 */

#include "large-file-offsets.h"
#include "posix-support.h"

#include "file-native.h"

#if defined(COMMON_HAS_POSIX_FILES)

#include "posix-descriptor.h"
#include "../functional/scope-exit.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#if defined(__linux__)
#include <sys/syscall.h>
#if !defined(STATX_TYPE) && __has_include(<linux/stat.h>)
#include <linux/stat.h>
#endif
#endif

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Maximum request representable by the native signed transfer count.
 */
constexpr std::size_t kMaxTransfer = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());
static_assert(sizeof(off_t) >= sizeof(std::int64_t));

/**
 * @brief The number of microseconds in a second and nanoseconds in a microsecond.
 */
constexpr std::int64_t kMicrosecondsPerSecond     = 1'000'000;
constexpr std::int64_t kNanosecondsPerMicrosecond = 1'000;

/**
 * @brief Retry an interruptible syscall until it completes or reports another error.
 * @tparam Operation Function that uses the POSIX negative-result convention.
 * @param operation Callable for the syscall.
 * @return Last syscall result, with errno intact on failure.
 */
template <class Operation>
auto RetryInterrupted(Operation operation) noexcept {
    auto result = operation();
    while (result < 0 && errno == EINTR) {
        result = operation();
    }
    return result;
}

/**
 * @brief Preserve the native failure of the immediately preceding call.
 * @return POSIX error code.
 */
std::error_code LastFileError() noexcept {
    return {errno, std::generic_category()};
}

/**
 * @brief Convert seconds and normalized nanoseconds to a Unix microsecond timestamp.
 * @param seconds Whole seconds at or before the timestamp.
 * @param nanos Nanoseconds since the whole second.
 * @return Representable timestamp or an empty value on overflow or invalid input.
 */
std::optional<FileTime> ConvertTimestamp(std::int64_t seconds, std::int64_t nanos) noexcept {
    if (nanos < 0 || nanos >= kMicrosecondsPerSecond * kNanosecondsPerMicrosecond) {
        return std::nullopt;
    }
    auto micros = nanos / kNanosecondsPerMicrosecond;
    // A negative second may extend below INT64_MIN before adding its fractional part.
    if (seconds < 0) {
        ++seconds;
        micros -= kMicrosecondsPerSecond;
    }
    const auto whole = CheckedMultiply(seconds, kMicrosecondsPerSecond);
    const auto count = whole ? CheckedAdd(*whole, micros) : std::nullopt;
    return count ? std::optional(FileTime(std::chrono::microseconds(*count))) : std::nullopt;
}

#if defined(UTIME_OMIT)
/**
 * @brief Validate a Unix timestamp and convert it to normalized time_t seconds and nanoseconds.
 * @param time Timestamp to encode.
 * @return Native timestamp, or an empty value if time_t cannot represent it.
 */
std::optional<timespec> MakeNativeTimestamp(FileTime time) noexcept {
    const auto count    = time.time_since_epoch().count();
    auto       seconds  = count / kMicrosecondsPerSecond;
    auto       fraction = count % kMicrosecondsPerSecond;
    if (fraction < 0) {
        --seconds;
        fraction += kMicrosecondsPerSecond;
    }
    if (!std::in_range<time_t>(seconds)) {
        return std::nullopt;
    }
    return timespec{
        static_cast<time_t>(seconds), static_cast<long>(fraction * kNanosecondsPerMicrosecond)};
}
#endif

/**
 * @brief Normalize the link-refusal status reported by different POSIX systems.
 * @param noFollow Whether O_NOFOLLOW was requested.
 * @return Error from opening the file.
 */
std::error_code OpenError(bool noFollow) noexcept {
    const auto error = LastFileError();
#if defined(__FreeBSD__) || defined(__DragonFly__)
    if (noFollow && error.value() == EMLINK) {
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    }
#elif defined(__NetBSD__)
    if (noFollow && error.value() == EFTYPE) {
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    }
#else
    static_cast<void>(noFollow);
#endif
    return error;
}

}  // namespace

/**
 * @brief Open a descriptor without waiting on special files, then check the opened inode.
 * @param path Valid filesystem path.
 * @param options Validated access, creation and link policy.
 * @param shareWrite Windows-only sharing policy.
 * @return Owned close-on-exec descriptor, or an error.
 */
Result<File::Native, std::error_code> OpenRegularFile(
    const std::filesystem::path& path,
    FileOpenOptions              options,
    [[maybe_unused]] bool        shareWrite) noexcept {
    using Opened = Result<File::Native, std::error_code>;
#if defined(O_CLOEXEC) && defined(O_NOCTTY)
    int flags = O_CLOEXEC | O_NONBLOCK | O_NOCTTY;
    switch (options.access_) {
    case FileAccess::READ:       flags |= O_RDONLY; break;
    case FileAccess::WRITE:      flags |= O_WRONLY; break;
    case FileAccess::READ_WRITE: flags |= O_RDWR; break;
    case FileAccess::APPEND:     flags |= O_WRONLY | O_APPEND; break;
    }
    if (options.disposition_ == FileDisposition::CREATE_EXCLUSIVE) {
        flags |= O_CREAT | O_EXCL;
    } else if (
        options.disposition_ == FileDisposition::OPEN_OR_CREATE ||
        options.disposition_ == FileDisposition::CREATE_OR_TRUNCATE) {
        flags |= O_CREAT;
    }
    if (options.no_follow_) {
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#else
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
    }

    const auto descriptor = RetryInterrupted([&] { return open(path.c_str(), flags, 0600); });
    if (descriptor < 0) {
        return Opened::Failure(OpenError(options.no_follow_));
    }
    ScopeExit   closeOnFailure([descriptor]() noexcept { close(descriptor); });
    struct stat status{};
    if (RetryInterrupted([&] { return fstat(descriptor, &status); }) < 0) {
        return Opened::Failure(LastFileError());
    }
    if (S_ISDIR(status.st_mode)) {
        return Opened::Failure(std::make_error_code(std::errc::is_a_directory));
    }
    if (!S_ISREG(status.st_mode) || status.st_size < 0) {
        return Opened::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    // Verify the exact opened inode before making a destructive change.
    if (options.disposition_ == FileDisposition::CREATE_OR_TRUNCATE ||
        options.disposition_ == FileDisposition::OPEN_TRUNCATED) {
        if (const auto error = SetNativeFileLength(descriptor, 0)) {
            return Opened::Failure(error);
        }
    }
    closeOnFailure.Release();
    return Opened::Success(descriptor);
#else
    static_cast<void>(path);
    static_cast<void>(options);
    return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Close the descriptor once to avoid closing a reused descriptor after an interrupt.
 * @param handle Descriptor being released.
 * @return Empty status or the native close error.
 */
std::error_code CloseNativeFile(File::Native handle) noexcept {
    return close(static_cast<int>(handle)) == 0 ? std::error_code{} : LastFileError();
}

/**
 * @brief Atomically duplicate while preserving close-on-exec behavior.
 * @param handle Borrowed existing descriptor.
 * @return Owned descriptor or a native error.
 */
Result<File::Native, std::error_code> DuplicateNativeFile(File::Native handle) noexcept {
    using Duplicated = Result<File::Native, std::error_code>;
    const auto descriptor = DuplicateCloseOnExec(static_cast<int>(handle), 0);
    return descriptor >= 0 ? Duplicated::Success(descriptor) : Duplicated::Failure(LastFileError());
}

/**
 * @brief Read directly into caller storage using POSIX I/O.
 * @param handle Borrowed open descriptor.
 * @param offset Valid nonnegative byte offset, or -1 to use the native file position.
 * @param output Nonempty destination span.
 * @return Count actually read or a native error.
 */
Result<std::size_t, std::error_code>
ReadNativeFile(File::Native handle, std::int64_t offset, std::span<std::uint8_t> output) noexcept {
    using Transfer        = Result<std::size_t, std::error_code>;
    const auto count      = std::min(output.size(), kMaxTransfer);
    const auto descriptor = static_cast<int>(handle);
    const auto copied     = RetryInterrupted([&] {
        return offset == -1 ? read(descriptor, output.data(), count)
                                : pread(descriptor, output.data(), count, static_cast<off_t>(offset));
    });
    return copied >= 0 ? Transfer::Success(static_cast<std::size_t>(copied))
                       : Transfer::Failure(LastFileError());
}

/**
 * @brief Write at an explicit offset or use the descriptor's O_APPEND mode.
 * @param handle Borrowed open descriptor.
 * @param offset Valid byte offset or -1 for an append descriptor.
 * @param input Nonempty caller-owned byte span.
 * @return Count actually written or a native error.
 */
Result<std::size_t, std::error_code> WriteNativeFileAt(
    File::Native                  handle,
    std::int64_t                  offset,
    std::span<const std::uint8_t> input) noexcept {
    using Transfer        = Result<std::size_t, std::error_code>;
    const auto descriptor = static_cast<int>(handle);
    const auto count      = std::min(input.size(), kMaxTransfer);
    const auto written    = RetryInterrupted([&] {
        // Linux applies O_APPEND even to pwrite. Append owners are only routed through write.
        return offset == -1 ? write(descriptor, input.data(), count)
                               : pwrite(descriptor, input.data(), count, static_cast<off_t>(offset));
    });
    return written >= 0 ? Transfer::Success(static_cast<std::size_t>(written))
                        : Transfer::Failure(LastFileError());
}

/**
 * @brief Query the size of the verified regular inode.
 * @param handle Borrowed descriptor.
 * @return Nonnegative byte length or an error.
 */
Result<std::int64_t, std::error_code> GetNativeFileLength(File::Native handle) noexcept {
    using Length = Result<std::int64_t, std::error_code>;
    struct stat status{};
    if (RetryInterrupted([&] { return fstat(static_cast<int>(handle), &status); }) < 0) {
        return Length::Failure(LastFileError());
    }
    if (status.st_size < 0 || !std::in_range<std::int64_t>(status.st_size)) {
        return Length::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Length::Success(static_cast<std::int64_t>(status.st_size));
}

/**
 * @brief Read metadata for the inode, using statx when the system offers true birth times.
 * @param handle Borrowed descriptor.
 * @return Metadata for the opened object, or a native query or conversion error.
 */
Result<FileInfo, std::error_code> GetNativeFileInfo(File::Native handle) noexcept {
    using Metadata        = Result<FileInfo, std::error_code>;
    const auto descriptor = static_cast<int>(handle);
    const auto overflow   = std::make_error_code(std::errc::value_too_large);
#if defined(SYS_statx) && defined(AT_EMPTY_PATH) && defined(STATX_BTIME)
    constexpr unsigned kRequired = STATX_SIZE | STATX_ATIME | STATX_MTIME;
    struct statx       extended{};
    if (RetryInterrupted([&] {
            return syscall(
                SYS_statx, descriptor, "", AT_EMPTY_PATH, kRequired | STATX_BTIME, &extended);
        }) == 0 &&
        (extended.stx_mask & kRequired) == kRequired) {
        if (!std::in_range<std::int64_t>(extended.stx_size)) {
            return Metadata::Failure(overflow);
        }
        FileInfo info{
            .size_ = static_cast<std::int64_t>(extended.stx_size),
            .last_accessed_ =
                ConvertTimestamp(extended.stx_atime.tv_sec, extended.stx_atime.tv_nsec),
            .last_modified_ =
                ConvertTimestamp(extended.stx_mtime.tv_sec, extended.stx_mtime.tv_nsec),
            .creation_time_ = std::nullopt};
        const bool hasCreationTime = (extended.stx_mask & STATX_BTIME) != 0;
        if (hasCreationTime) {
            info.creation_time_ =
                ConvertTimestamp(extended.stx_btime.tv_sec, extended.stx_btime.tv_nsec);
        }
        if (!info.last_accessed_ || !info.last_modified_ ||
            (hasCreationTime && !info.creation_time_)) {
            return Metadata::Failure(overflow);
        }
        return Metadata::Success(info);
    }
    // Older kernels, sandbox policies and some mounts only support fstat.
#endif
    struct stat status{};
    if (RetryInterrupted([&] { return fstat(descriptor, &status); }) < 0) {
        return Metadata::Failure(LastFileError());
    }
    if (status.st_size < 0 || !std::in_range<std::int64_t>(status.st_size)) {
        return Metadata::Failure(overflow);
    }
#ifdef __APPLE__
    const auto& accessed = status.st_atimespec;
    const auto& modified = status.st_mtimespec;
#else
    const auto& accessed = status.st_atim;
    const auto& modified = status.st_mtim;
#endif
    FileInfo info{
        .size_          = static_cast<std::int64_t>(status.st_size),
        .last_accessed_ = ConvertTimestamp(accessed.tv_sec, accessed.tv_nsec),
        .last_modified_ = ConvertTimestamp(modified.tv_sec, modified.tv_nsec),
        .creation_time_ = std::nullopt};
    if (!info.last_accessed_ || !info.last_modified_) {
        return Metadata::Failure(overflow);
    }
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__)
    const auto& birth = status.st_birthtimespec;
    // stat on these systems cannot separately report a missing birth timestamp.
    if (birth.tv_nsec >= 0 && (birth.tv_sec != 0 || birth.tv_nsec != 0)) {
        info.creation_time_ = ConvertTimestamp(birth.tv_sec, birth.tv_nsec);
        if (!info.creation_time_) {
            return Metadata::Failure(overflow);
        }
    }
#endif
    return Metadata::Success(info);
}

/**
 * @brief Update access and modification timestamps on the opened inode.
 * @param handle Borrowed descriptor.
 * @param lastAccessed Wall-clock access time.
 * @param lastModified Wall-clock content modification time.
 * @return Empty status, a range error, unsupported, or a native filesystem error.
 */
std::error_code
SetNativeFileTimes(File::Native handle, FileTime lastAccessed, FileTime lastModified) noexcept {
#if defined(UTIME_OMIT)
    const auto access       = MakeNativeTimestamp(lastAccessed);
    const auto modification = MakeNativeTimestamp(lastModified);
    if (!access || !modification) {
        return std::make_error_code(std::errc::value_too_large);
    }
    const timespec times[] = {*access, *modification};
    if (RetryInterrupted([&] { return futimens(static_cast<int>(handle), times); }) == 0) {
        return {};
    }
    const auto error = LastFileError();
    return error == std::errc::function_not_supported
               ? std::make_error_code(std::errc::operation_not_supported)
               : error;
#else
    static_cast<void>(handle);
    static_cast<void>(lastAccessed);
    static_cast<void>(lastModified);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

/**
 * @brief Resize using ftruncate without changing the descriptor's OS position.
 * @param handle Borrowed writable descriptor.
 * @param length Valid nonnegative byte length.
 * @return Empty status or a native error.
 */
std::error_code SetNativeFileLength(File::Native handle, std::int64_t length) noexcept {
    const auto status = RetryInterrupted(
        [&] { return ftruncate(static_cast<int>(handle), static_cast<off_t>(length)); });
    return status == 0 ? std::error_code{} : LastFileError();
}

/**
 * @brief Flush dirty data and metadata using fsync.
 * @param handle Borrowed writable descriptor.
 * @return Empty status or a native error.
 */
std::error_code FlushNativeFile(File::Native handle) noexcept {
    return RetryInterrupted([handle] { return fsync(static_cast<int>(handle)); }) == 0
               ? std::error_code{}
               : LastFileError();
}

/**
 * @brief Apply a nonblocking POSIX record lock from offset zero through future EOF.
 * @param handle Borrowed descriptor.
 * @param mode Lock to acquire, or empty to release.
 * @return Empty status, contention, an unsupported status, or a native error.
 */
std::error_code SetNativeFileLock(
    File::Native                  handle,
    std::optional<File::LockMode> mode) noexcept {
#if defined(F_SETLK) && !defined(__Fuchsia__)
    struct flock lock{};
    lock.l_type   = F_UNLCK;
    lock.l_whence = SEEK_SET;
    if (mode) {
        lock.l_type = *mode == File::LockMode::SHARED ? F_RDLCK : F_WRLCK;
    }
    // Zero length covers the whole file even when it is empty or subsequently grows.
    if (RetryInterrupted([&] { return fcntl(static_cast<int>(handle), F_SETLK, &lock); }) == 0) {
        return {};
    }
    const auto error = LastFileError();
    if (mode && (error == std::errc::permission_denied ||
                 error == std::errc::resource_unavailable_try_again ||
                 error == std::errc::operation_would_block)) {
        return std::make_error_code(std::errc::resource_unavailable_try_again);
    }
    return error == std::errc::function_not_supported
               ? std::make_error_code(std::errc::operation_not_supported)
               : error;
#else
    static_cast<void>(handle);
    static_cast<void>(mode);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Detail

#endif
