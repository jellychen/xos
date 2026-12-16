/**
 * @file region.cc
 * @brief Implement POSIX mapping and port lifetime management.
 */

#include "../target.h"

#if defined(XOS_SME_POSIX)

#if !defined(_FILE_OFFSET_BITS) && !defined(__APPLE__) && !defined(__ANDROID__)
#define _FILE_OFFSET_BITS 64
#endif
#include "../region.h"

#if defined(__APPLE__)
#include "../apple/reserve.h"
#elif defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 21)
#include "../linux/reserve.h"
#endif

#include <algorithm>
#include <cerrno>
#include <limits>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::Sme::Detail {

namespace {

/**
 * @brief Capture the current POSIX failure.
 * @return Preserved error code.
 */
std::error_code LastError() noexcept {
    return {errno, std::generic_category()};
}

/**
 * @brief Retry interrupted advisory locks without hiding contention.
 * @param file Owned descriptor.
 * @param operation Lock flags.
 * @return Zero on success, negative on failure.
 */
int ApplyLock(int file, int operation) noexcept {
    int status;
    do {
        status = flock(file, operation);
    } while (status < 0 && errno == EINTR);
    return status;
}

/**
 * @brief Reserve physical backing before exposing pages to writers.
 * @param file Unoccupied service descriptor.
 * @param size Positive total extent in bytes.
 * @return Storage error or success.
 */
std::error_code Reserve(int file, off_t size) noexcept {
    if (ftruncate(file, 0) < 0) {
        return LastError();
    }
#if defined(__APPLE__) || (defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 21))
    const auto status = ReserveNative(file, size);
    if (status != std::errc::operation_not_supported) {
        return status;
    }
#endif

    /*
     * A sparse extent could produce SIGBUS during a later send on a full filesystem.
     */
    static constexpr char kZeroes[65536]{};
    off_t                 offset = 0;
    while (offset < size) {
        const auto count =
            static_cast<std::size_t>(std::min<off_t>(size - offset, sizeof(kZeroes)));
        const auto written = pwrite(file, kZeroes, count, offset);
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return written < 0 ? LastError() : std::make_error_code(std::errc::io_error);
        }
        offset += written;
    }
    return {};
}

}  // namespace

/**
 * @brief Release native resources including any remaining locks.
 */
Region::~Region() {
    if (data_) {
        munmap(data_, mapped_);
    }
    if (lease_ >= 0) {
        close(lease_);
    }
    if (file_ >= 0) {
        close(file_);
    }
}

/**
 * @brief Locate the private service namespace shared by open and discovery.
 * @param directory Optional application-owned base directory.
 * @return Absolute native directory or a permission or filesystem error.
 * @throws std::bad_alloc If the path cannot be allocated.
 */
Result<std::filesystem::path> Region::Directory(const std::string& directory) {
    /*
     * Keep all names inside an owner-only directory. Explicit directories also work
     * in application containers whose default temporary directories differ.
     */
    std::error_code error;
    auto            root = directory.empty() ? std::filesystem::temp_directory_path(error)
                                             : std::filesystem::path(directory);
    if (error) {
        return error;
    }
    root = std::filesystem::absolute(root, error);
    if (error) {
        return error;
    }
    root /= "xos-sme-" + std::to_string(geteuid());
    if (mkdir(root.c_str(), 0700) < 0 && errno != EEXIST) {
        return LastError();
    }
    struct stat folder{};
    if (lstat(root.c_str(), &folder) < 0) {
        return LastError();
    }
    if (!S_ISDIR(folder.st_mode) || folder.st_uid != geteuid() || (folder.st_mode & 0077)) {
        return std::make_error_code(std::errc::permission_denied);
    }
    return std::move(root);
}

/**
 * @brief Open a private backing object and acquire its administrative lock.
 * @param directory Existing private parent, or empty to select the local default.
 * @param leaf Encoded service name.
 * @param create Allow creating a missing service.
 * @return Native status or success with the administrative lock held.
 * @throws std::bad_alloc If path construction fails.
 */
std::error_code Region::Open(const std::string& directory, const std::string& leaf, bool create) {
    auto parent = Directory(directory);
    if (!parent) {
        return parent.GetError();
    }
    const auto& root = parent.GetValue();
    path_            = root / leaf;
    for (std::uint32_t i = 0; i < kMaxPorts; ++i) {
        leases_[i] = root / (leaf + "." + std::to_string(i));
    }

    /*
     * A concurrent last close may unlink an inode after open but before flock.
     * Retry on the new name to avoid splitting a service into disjoint mappings.
     */
    for (;;) {
        file_ = open(path_.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT : 0), 0600);
        if (file_ < 0) {
            return LastError();
        }
        if (auto status = Lock()) {
            return status;
        }
        struct stat metadata{};
        if (fstat(file_, &metadata) < 0) {
            return LastError();
        }
        if (metadata.st_nlink == 0) {
            close(file_);
            file_ = -1;
            continue;
        }
        if (!S_ISREG(metadata.st_mode) || metadata.st_nlink != 1 || metadata.st_uid != geteuid() ||
            (metadata.st_mode & 0077)) {
            return std::make_error_code(std::errc::permission_denied);
        }
        length_ = static_cast<std::uint64_t>(metadata.st_size);
        return {};
    }
}

/**
 * @brief Map the complete service or a control prefix while locked.
 * @param length Byte extent, including control storage.
 * @param initialize Reserve and resize an unused service.
 * @return An error or success with the new mapping installed.
 */
std::error_code Region::Map(std::size_t length, bool initialize) noexcept {
    if (static_cast<std::uint64_t>(length) >
        static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
        return std::make_error_code(std::errc::value_too_large);
    }
    if (data_) {
        munmap(data_, mapped_);
        data_ = nullptr;
    }
    if (initialize) {
        if (auto status = Reserve(file_, static_cast<off_t>(length))) {
            return status;
        }
        length_ = length;
    }
    void* view = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, file_, 0);
    if (view == MAP_FAILED) {
        return LastError();
    }
    data_   = view;
    mapped_ = length;
    return {};
}

/**
 * @brief Serialize service admission and recovery across processes.
 * @return Native lock status.
 */
std::error_code Region::Lock() noexcept {
    return ApplyLock(file_, LOCK_EX) == 0 ? std::error_code{} : LastError();
}

/**
 * @brief End an administrative transaction.
 */
void Region::Unlock() noexcept {
    ApplyLock(file_, LOCK_UN);
}

/**
 * @brief Check a kernel lease while administratively locked.
 * @param index Port index to query.
 * @return True if held or liveness cannot safely be determined.
 */
bool Region::IsAlive(std::uint32_t index) const noexcept {
    /*
     * Each port has a distinct open file description, including same-process ports.
     * Only a successful exclusive probe or a missing lease proves death.
     */
    const int probe = open(leases_[index].c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (probe < 0) {
        return errno != ENOENT;
    }
    const bool held = ApplyLock(probe, LOCK_EX | LOCK_NB) != 0;
    close(probe);
    return held;
}

/**
 * @brief Reserve a crash-released lease while administratively locked.
 * @param index Vacant port index.
 * @return Kernel lease status.
 */
std::error_code Region::Claim(std::uint32_t index) noexcept {
    lease_ = open(leases_[index].c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lease_ < 0 || ApplyLock(lease_, LOCK_EX | LOCK_NB) != 0) {
        return LastError();
    }
    return {};
}

/**
 * @brief Remove a retired port lease under the administrative lock.
 * @param index Retired port index.
 */
void Region::Drop(std::uint32_t index) noexcept {
    unlink(leases_[index].c_str());
}

/**
 * @brief Retire an unoccupied service name while administratively locked.
 */
void Region::Remove() noexcept {
    unlink(path_.c_str());
}

}  // namespace XOS::Sme::Detail
#endif
