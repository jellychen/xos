/**
 * @file desktop-folder.mm
 * @brief Keep Finder's desktop entry on the local filesystem while serving all edits in Strata.
 */

#include "../desktop-folder.h"
#include "../desktop.h"
#include <array>
#include <cstdlib>
#include <fcntl.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::PocketFolder::Platform {

using Status = Strata::Dev::Status;

/**
 * @brief Pin the user's empty folder and reserve a private, user-only mount point.
 * @param root Previously created empty desktop directory.
 * @param identity Original identity checked before changing its mode.
 * @return Detailed admission status.
 */
Status DesktopFolder::Prepare(const std::filesystem::path& root, const std::string& identity) {
    if (directory_ >= 0 || identity.empty() || DiskIdentity(root) != identity) {
        return Status::CONFLICT;
    }
    const int   fd = open(root.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat opened{}, current{};
    if (fd < 0) {
        return Status::IO_ERROR;
    }
    if (fstat(fd, &opened) || lstat(root.c_str(), &current) || opened.st_ino != current.st_ino ||
        opened.st_dev != current.st_dev || DiskIdentity(root) != identity) {
        close(fd);
        return Status::CONFLICT;
    }
    directory_ = fd;
    std::error_code error;
    const auto      temporary = std::filesystem::temp_directory_path(error);
    if (error) {
        return Status::IO_ERROR;
    }
    const auto parent = std::filesystem::canonical(temporary, error);
    if (error || fchmod(directory_, 0500)) {
        return Status::IO_ERROR;
    }
    auto candidate = (parent / "PocketFolder.XXXXXX").string();
    if (!mkdtemp(candidate.data())) {
        return Status::IO_ERROR;
    }
    backing_  = std::move(candidate);
    identity_ = DiskIdentity(backing_);
    return identity_.empty() ? Status::IO_ERROR : Status::SUCCESS;
}

/**
 * @brief Test ownership without traversing the link into the mounted driver.
 * @param name Link component.
 * @param inode Recorded link number.
 * @return True only for the original link and destination.
 */
bool DesktopFolder::Owns(const std::string& name, std::uint64_t inode) const {
    struct stat entry{};
    if (fstatat(directory_, name.c_str(), &entry, AT_SYMLINK_NOFOLLOW) || !S_ISLNK(entry.st_mode) ||
        entry.st_ino != inode) {
        return false;
    }
    std::array<char, PATH_MAX> text{};
    const auto length = readlinkat(directory_, name.c_str(), text.data(), text.size());
    return length > 0 &&
           std::string_view(text.data(), static_cast<std::size_t>(length)) == backing_ + "/" + name;
}

/**
 * @brief Reconcile workspace links on a catalog change without overwriting user entries.
 * @param names Current workspace names.
 * @return SUCCESS when each workspace is reachable from the public directory.
 */
Status DesktopFolder::Update(const std::vector<std::string>& names) {
    if (names == names_) {
        return Status::SUCCESS;
    }
    const std::set<std::string_view> keep(names.begin(), names.end());
    for (const auto& name : names) {
        if (name.empty() || name == "." || name == ".." || name.find('/') != name.npos ||
            name.find('\0') != name.npos) {
            return Status::INVALID_ARGUMENT;
        }
    }
    if (fchmod(directory_, 0700)) {
        return Status::IO_ERROR;
    }
    Status result = Status::SUCCESS;
    for (auto it = links_.begin(); it != links_.end();) {
        if (keep.contains(it->first)) {
            ++it;
            continue;
        }
        if (Owns(it->first, it->second) && unlinkat(directory_, it->first.c_str(), 0)) {
            result = Status::IO_ERROR;
            break;
        }
        it = links_.erase(it);
    }
    for (const auto& name : names) {
        if (result != Status::SUCCESS || links_.contains(name)) {
            continue;
        }
        const auto destination = backing_ + "/" + name;
        if (symlinkat(destination.c_str(), directory_, name.c_str())) {
            result = errno == EEXIST ? Status::ALREADY_EXISTS : Status::IO_ERROR;
            break;
        }
        struct stat entry{};
        if (fstatat(directory_, name.c_str(), &entry, AT_SYMLINK_NOFOLLOW) ||
            !S_ISLNK(entry.st_mode)) {
            result = Status::CONFLICT;
            break;
        }
        links_.emplace(name, entry.st_ino);
    }
    if (fchmod(directory_, 0500)) {
        return Status::IO_ERROR;
    }
    if (result == Status::SUCCESS) {
        names_ = names;
    }
    return result;
}

/**
 * @brief Never recursively remove a desktop folder or follow a replacement link.
 */
DesktopFolder::~DesktopFolder() {
    if (directory_ >= 0) {
        if (fchmod(directory_, 0700) == 0) {
            for (const auto& [name, inode] : links_) {
                if (Owns(name, inode)) {
                    unlinkat(directory_, name.c_str(), 0);
                }
            }
        }
        close(directory_);
    }
    if (!identity_.empty() && DiskIdentity(backing_) == identity_) {
        rmdir(backing_.c_str());
    }
}

}  // namespace XOS::PocketFolder::Platform
