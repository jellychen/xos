/**
 * @file native-directory-posix.cc
 * @brief Enumerates POSIX directories and opens children relative to their parent descriptors.
 */

#include "large-file-offsets.h"
#include "posix-support.h"

#include "native-directory.h"

#if defined(COMMON_HAS_POSIX_DIRECTORY)

#include "../functional/scope-exit.h"
#include "../numerics/checked-math.h"

#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Open a directory stream without leaking its close-on-exec descriptor.
 * @param parent Parent directory descriptor, or AT_FDCWD for an explicit root.
 * @param name Null-terminated native path or child name.
 * @param flags Root or child resolution flags.
 * @return Owned stream or a native error.
 */
Result<DIR*, std::error_code> OpenStream(int parent, const char* name, int flags) noexcept {
    using Stream = Result<DIR*, std::error_code>;
    int descriptor;
    do {
        descriptor = openat(parent, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | flags);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) {
        const auto error = errno;
        // Some BSDs use a dedicated status when O_NOFOLLOW rejects the final component.
#if defined(__FreeBSD__) || defined(__DragonFly__)
        if ((flags & O_NOFOLLOW) != 0 && error == EMLINK) {
            return Stream::Failure(std::make_error_code(std::errc::too_many_symbolic_link_levels));
        }
#elif defined(__NetBSD__)
        if ((flags & O_NOFOLLOW) != 0 && error == EFTYPE) {
            return Stream::Failure(std::make_error_code(std::errc::too_many_symbolic_link_levels));
        }
#endif
        return Stream::Failure(std::error_code(error, std::generic_category()));
    }
    if (auto* stream = fdopendir(descriptor)) {
        return Stream::Success(stream);
    }
    const std::error_code error(errno, std::generic_category());
    close(descriptor);
    return Stream::Failure(error);
}

/**
 * @brief Map a POSIX mode to a directory enumeration entry kind.
 * @param mode Metadata for an entry opened without resolving links.
 * @return Regular file, directory, link, or other.
 */
FileEntryType EntryType(mode_t mode) noexcept {
    if (S_ISREG(mode)) {
        return FileEntryType::FILE;
    }
    if (S_ISDIR(mode)) {
        return FileEntryType::DIRECTORY;
    }
    return S_ISLNK(mode) ? FileEntryType::LINK : FileEntryType::OTHER;
}

/**
 * @brief Convert a native modification timestamp without overflowing the wall clock type.
 * @param info Entry metadata returned by fstatat.
 * @return Unix timestamp floored to milliseconds, or empty if out of range.
 */
std::optional<SystemTime> LastModified(const struct stat& info) noexcept {
#ifdef __APPLE__
    const auto& time = info.st_mtimespec;
#else
    const auto& time = info.st_mtim;
#endif
    if (!std::in_range<std::int64_t>(time.tv_sec)) {
        return std::nullopt;
    }
    const auto whole = CheckedMultiply<std::int64_t>(static_cast<std::int64_t>(time.tv_sec), 1000);
    if (!whole) {
        return std::nullopt;
    }
    const auto instant = CheckedAdd<std::int64_t>(*whole, time.tv_nsec / 1000000);
    return instant ? std::optional(SystemTime(std::chrono::milliseconds(*instant))) : std::nullopt;
}

}  // namespace

/**
 * @brief Owns a POSIX directory stream and borrows its current entry record.
 */
struct NativeDirectory::Cursor {
    /**
     * @brief Close the stream and its descriptor.
     */
    ~Cursor() {
        closedir(stream_);
    }

    /**
     * @brief Owned stream with an atomically close-on-exec descriptor.
     */
    DIR* stream_;

    /**
     * @brief Record valid until the next read on this stream.
     */
    const struct dirent* current_ = nullptr;
};

/**
 * @brief Adopt a POSIX cursor.
 * @param cursor Owned stream and record pointer.
 */
NativeDirectory::NativeDirectory(std::unique_ptr<Cursor> cursor) noexcept
    : cursor_(std::move(cursor)) {
}

/**
 * @brief Transfer the directory stream.
 * @param other Cursor to consume.
 */
NativeDirectory::NativeDirectory(NativeDirectory&& other) noexcept = default;

/**
 * @brief Close the directory stream when it is still owned here.
 */
NativeDirectory::~NativeDirectory() = default;

/**
 * @brief Wrap an open stream, including cleanup if allocating the cursor throws.
 * @param handle Owned DIR pointer.
 * @return Owning native cursor.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::Adopt(void* handle) {
    auto*     stream = static_cast<DIR*>(handle);
    ScopeExit closeOnFailure([stream]() noexcept { closedir(stream); });
    auto      cursor = std::make_unique<Cursor>();
    cursor->stream_  = stream;
    closeOnFailure.Release();
    return Result<NativeDirectory, std::error_code>::Success(NativeDirectory(std::move(cursor)));
}

/**
 * @brief Open the starting directory using the caller's native path.
 * @param path Valid native root path.
 * @return Native cursor or the open error.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenRoot(
    const std::filesystem::path& path) {
    const auto stream = OpenStream(AT_FDCWD, path.c_str(), 0);
    return stream ? Adopt(stream.GetValue())
                  : Result<NativeDirectory, std::error_code>::Failure(stream.GetError());
}

/**
 * @brief Open the current child through an already-open parent, rejecting a final symlink.
 * @return Native child cursor or the open error.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenChild() const {
    using Directory  = Result<NativeDirectory, std::error_code>;
    const int parent = dirfd(cursor_->stream_);
    if (parent < 0) {
        return Directory::Failure({errno, std::generic_category()});
    }
    const auto stream = OpenStream(parent, cursor_->current_->d_name, O_NOFOLLOW);
    return stream ? Adopt(stream.GetValue()) : Directory::Failure(stream.GetError());
}

/**
 * @brief Read an entry while distinguishing EOF from a failed readdir call.
 * @return True for a record, false at EOF, or a read error.
 */
Result<bool, std::error_code> NativeDirectory::Advance() noexcept {
    using EntryState = Result<bool, std::error_code>;
    do {
        errno             = 0;
        cursor_->current_ = readdir(cursor_->stream_);
    } while (!cursor_->current_ && errno == EINTR);
    if (!cursor_->current_ && errno != 0) {
        return EntryState::Failure(std::error_code(errno, std::generic_category()));
    }
    return EntryState::Success(cursor_->current_ != nullptr);
}

/**
 * @brief Borrow the current filename directly from the stream's entry storage.
 * @return Borrowed filename valid until the stream next advances.
 */
NativeDirectory::NameView NativeDirectory::CurrentName() const noexcept {
    return cursor_->current_->d_name;
}

/**
 * @brief Read the current entry's metadata relative to the parent stream.
 * @return Native metadata with an empty display path, or an error.
 */
Result<FileEntry, std::error_code> NativeDirectory::ReadInfo() const noexcept {
    using Info       = Result<FileEntry, std::error_code>;
    const int parent = dirfd(cursor_->stream_);
    if (parent < 0) {
        return Info::Failure({errno, std::generic_category()});
    }
    struct stat info{};
    int         status;
    do {
        status = fstatat(parent, cursor_->current_->d_name, &info, AT_SYMLINK_NOFOLLOW);
    } while (status < 0 && errno == EINTR);
    if (status < 0) {
        return Info::Failure(std::error_code(errno, std::generic_category()));
    }
    FileEntry entry;
    entry.type_     = EntryType(info.st_mode);
    entry.modified_ = LastModified(info);
    if (entry.type_ == FileEntryType::FILE && info.st_size >= 0) {
        entry.size_ = static_cast<std::uintmax_t>(info.st_size);
    }
    return Info::Success(std::move(entry));
}

/**
 * @brief Match a POSIX filename using the native glob engine.
 * @param pattern Null-terminated pattern without a path separator.
 * @return True for a matching entry name.
 */
bool NativeDirectory::Matches(const std::filesystem::path::string_type& pattern) const {
    return fnmatch(pattern.c_str(), cursor_->current_->d_name, FNM_NOESCAPE) == 0;
}

}  // namespace XOS::Common::Detail

#endif
