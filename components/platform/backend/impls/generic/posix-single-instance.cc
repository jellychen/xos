/**
 * @file posix-single-instance.cc
 * @brief Holds an exclusive advisory lock in the application data directory on POSIX targets.
 */

#include "../../backend-internal.h"
#include "../../process-native.h"
#include "../../../../../common/functional/scope-exit.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Keeps a native descriptor open until the application releases its lock.
 */
struct InstanceFile {
    /**
     * @brief Takes ownership after the descriptor passes identity and locking checks.
     * @param descriptor Descriptor with an exclusive lock.
     */
    explicit InstanceFile(int descriptor) noexcept : descriptor_(descriptor) {
    }

    /**
     * @brief Releases the lock and closes the descriptor.
     */
    ~InstanceFile() {
        flock(descriptor_, LOCK_UN);
        close(descriptor_);
    }

    // The open file description owns the actual advisory lock.
    int descriptor_;
};

}  // namespace

/**
 * @brief Acquires a non-blocking file lock with an owner-only local descriptor.
 * @param path Absolute lock file under the application data directory.
 * @return Owning descriptor, a conflict, or the first native file error.
 */
Result<std::shared_ptr<void>> LockNativeApplication(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) {
        return FileError({errno, std::generic_category()});
    }
    XOS::Common::ScopeExit closeFile([&]() noexcept { close(fd); });
    struct stat       identity{};
    if (fstat(fd, &identity) != 0) {
        return FileError({errno, std::generic_category()});
    }
    if (!S_ISREG(identity.st_mode) || identity.st_uid != geteuid() || identity.st_nlink != 1) {
        return Error{
            ErrorCode::PERMISSION_DENIED, "The application lock file is not privately owned"};
    }
    int result;
    do {
        result = flock(fd, LOCK_EX | LOCK_NB);
    } while (result != 0 && errno == EINTR);
    if (result != 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            return Error{ErrorCode::CONFLICT, "Another application instance holds the lock"};
        }
        return FileError({errno, std::generic_category()});
    }
    // Retain the inode at the stable path so simultaneous processes always lock the same file.
    auto owner = std::make_shared<InstanceFile>(fd);
    closeFile.Release();
    return std::shared_ptr<void>(std::move(owner));
}

}  // namespace XOS::Platform::Internal
