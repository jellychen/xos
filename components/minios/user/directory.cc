/**
 * @file directory.cc
 * @brief Native directory ownership and position management.
 */

#include "user/directory-stream.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"
#if !defined(MINIOS_FOREGROUND_USER)
#include "user/include/sys/mman.h"
#endif

namespace {

#if defined(MINIOS_FOREGROUND_USER)
/*
 * Foreground programs have no anonymous mappings. Keep stream buffers separate
 * from descriptor numbers so a high numbered duplicate can still be adopted.
 */
constinit DIR g_streams[32]{};
#endif

/**
 * @brief Allocates private entry storage without closing the descriptor on failure.
 * @param fd Validated open directory descriptor.
 * @return Owned stream or null with errno set.
 */
DIR* Adopt(int fd) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    for (auto& stream : g_streams) {
        unsigned available = 0;
        if (__atomic_compare_exchange_n(
                &stream.reserved_, &available, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            stream.fd_ = fd;
            return &stream;
        }
    }
    errno = EMFILE;
    return nullptr;
#else
    auto* stream = static_cast<DIR*>(
        mmap(nullptr, sizeof(DIR), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (stream == MAP_FAILED) {
        return nullptr;
    }
    stream->fd_ = fd;
    return stream;
#endif
}

}  // namespace

/**
 * @brief Opens a directory with close-on-exec enabled.
 * @param path NUL-terminated directory pathname.
 * @return Owned stream or null with errno set.
 */
extern "C" DIR* opendir(const char* path) noexcept {
    const int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return nullptr;
    }

    DIR* stream = Adopt(fd);
    if (!stream) {
        const int saved = errno;
        static_cast<void>(close(fd));
        errno = saved;
    }
    return stream;
}

/**
 * @brief Takes ownership of a readable directory descriptor on success only.
 * @param fd Open descriptor whose current position is retained.
 * @return Owned stream or null with errno set.
 */
extern "C" DIR* fdopendir(int fd) noexcept {
    /*
     * Check access before file type so a write-only descriptor reports EBADF.
     */
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0) {
        return nullptr;
    }
    if ((flags & O_ACCMODE) == O_WRONLY) {
        errno = EBADF;
        return nullptr;
    }

    struct stat status{};
    if (fstat(fd, &status)) {
        return nullptr;
    }
    if (!S_ISDIR(status.st_mode)) {
        errno = ENOTDIR;
        return nullptr;
    }
    return Adopt(fd);
}

/**
 * @brief Borrows the descriptor until the stream closes.
 * @param directory Live directory stream.
 * @return Descriptor owned by the stream.
 */
extern "C" int dirfd(DIR* directory) noexcept {
    return directory->fd_;
}

/**
 * @brief Queries the next entry position.
 * @param directory Live directory stream.
 * @return Opaque position or -1 with errno set.
 */
extern "C" long telldir(DIR* directory) noexcept {
    return lseek(directory->fd_, 0, SEEK_CUR);
}

/**
 * @brief Restores a saved position on the same stream.
 * @param directory Live directory stream.
 * @param position Cookie returned by telldir before any subsequent rewind.
 */
extern "C" void seekdir(DIR* directory, long position) noexcept {
    static_cast<void>(lseek(directory->fd_, position, SEEK_SET));
}

/**
 * @brief Returns the stream to its initial position.
 * @param directory Live directory stream.
 */
extern "C" void rewinddir(DIR* directory) noexcept {
    static_cast<void>(lseek(directory->fd_, 0, SEEK_SET));
}

/**
 * @brief Closes the descriptor and releases the entry buffer.
 * @param directory Owned stream consumed by this call.
 * @return Zero or -1 with errno set.
 */
extern "C" int closedir(DIR* directory) noexcept {
    const int result = close(directory->fd_);
#if defined(MINIOS_FOREGROUND_USER)
    __atomic_store_n(&directory->reserved_, 0U, __ATOMIC_RELEASE);
    return result;
#else
    const int saved    = errno;
    const int released = munmap(directory, sizeof(DIR));
    if (result) {
        errno = saved;
        return result;
    }
    return released;
#endif
}

/**
 * @brief Returns the next borrowed entry of an open directory stream.
 * @param directory Live stream pointer.
 * @return Entry or null at EOF or after errno is set.
 */
extern "C" dirent* readdir(DIR* directory) noexcept {
    const int result = XOS::MiniOS::User::ReadDirectoryEntry(directory, &directory->entry_);
    if (result < 0) {
        errno = -result;
    }
    return result == 1 ? &directory->entry_ : nullptr;
}

/**
 * @brief Reads a single entry into caller-owned storage.
 * @param directory Live stream whose cursor advances only after delivery.
 * @param entry Writable record large enough for any supported basename.
 * @param result Receives entry on success or null at end or on error.
 * @return Zero for an entry or end of stream, otherwise a positive error number.
 */
extern "C" int readdir_r(DIR* directory, struct dirent* entry, struct dirent** result) noexcept {
    const int status = XOS::MiniOS::User::ReadDirectoryEntry(directory, entry);
    *result          = status == 1 ? entry : nullptr;
    return status < 0 ? -status : 0;
}
