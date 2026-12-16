/**
 * @file posix.cc
 * @brief Reserves a private volume name atomically on POSIX hosts.
 */

#include "desktop.h"
#include "instance.h"
#include <sys/file.h>
#include <sys/stat.h>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Derive a local preferences namespace for the physical disk file.
 * @param path Existing storage file.
 * @return Host identifier or empty when no reliable identity is available.
 */
std::string DiskIdentity(const std::filesystem::path& path) {
    struct stat info{};
    if (stat(path.c_str(), &info) != 0) {
        return {};
    }
    auto id = std::to_string(info.st_dev) + "." + std::to_string(info.st_ino);
#ifdef __APPLE__
    id += "." + std::to_string(info.st_birthtimespec.tv_sec) + "." +
          std::to_string(info.st_birthtimespec.tv_nsec);
#endif
    return "disk.v1." + id + ".";
}

/**
 * @brief Reserve a new file without truncating existing contents.
 * @param path Absolute destination.
 * @return Creation status.
 */
Strata::Dev::Status Reserve(const std::filesystem::path& path) {
    using Strata::Dev::Status;
    const int descriptor = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (descriptor >= 0) {
        return close(descriptor) == 0 ? Status::SUCCESS : Status::IO_ERROR;
    }
    switch (errno) {
    case EEXIST: return Status::ALREADY_EXISTS;
    case ENOSPC: return Status::NO_SPACE;
    case EACCES: return Status::ACCESS_DENIED;
    case ENOENT: return Status::NOT_FOUND;
    default:     return Status::IO_ERROR;
    }
}

/**
 * @brief Release the descriptor without unlinking an inode another process may own.
 */
Instance::~Instance() {
    if (file_ >= 0) {
        close(file_);
    }
}

/**
 * @brief Claim the profile or post a wake request to its primary owner.
 * @param profile Absolute directory containing the instance lock.
 * @return Primary, signaled secondary, or a real filesystem failure.
 */
Admission Instance::Acquire(const std::filesystem::path& profile) {
    std::error_code error;
    if (file_ >= 0 || !profile.is_absolute()) {
        return Admission::FAILED;
    }
    std::filesystem::create_directories(profile, error);
    if (error) {
        return Admission::FAILED;
    }
    file_ =
        open((profile / "instance.lock").c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (file_ < 0) {
        return Admission::FAILED;
    }
    if (flock(file_, LOCK_EX | LOCK_NB) == 0) {
        return Admission::PRIMARY;
    }
    if (errno != EWOULDBLOCK) {
        return Admission::FAILED;
    }
    // Repeated launches overwrite the same flag before the next UI tick.
    return pwrite(file_, "1", 1, 0) == 1 ? Admission::NOTIFIED : Admission::FAILED;
}

/**
 * @brief Atomically consume a pending request on the UI thread.
 * @return True when the main window should be raised.
 */
bool Instance::Wake() {
    char flag = 0;
    return pread(file_, &flag, 1, 0) == 1 && ftruncate(file_, 0) == 0;
}

}  // namespace XOS::PocketFolder::Platform
