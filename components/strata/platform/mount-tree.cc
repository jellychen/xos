/**
 * @file mount-tree.cc
 * @brief Keep directory management outside mounted filesystem operations.
 */

#include "mount-tree.h"

#include "../fs/workspace-catalog.h"

#include <cerrno>
#include <climits>
#include <fcntl.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Adapt a positive storage error to the host callback convention.
 * @param error Native errno value.
 * @return Zero for success or minus one after setting errno.
 */
int Result(int error) {
    if (!error) {
        return 0;
    }
    errno = error;
    return -1;
}

/**
 * @brief Require a canonical path so aliases cannot bypass root protection.
 * @param path Path supplied by a host adapter.
 * @return True for the root or one or more non-special components.
 */
bool Valid(const std::string& path) {
    if (!path.starts_with('/') || path.find('\0') != path.npos) {
        return false;
    }
    std::string_view rest(path);
    rest.remove_prefix(1);
    while (!rest.empty()) {
        const auto end  = rest.find('/');
        const auto name = rest.substr(0, end);
        if (name.empty() || name == "." || name == ".." || name.find('\\') != name.npos) {
            return false;
        }
        if (end == rest.npos) {
            break;
        }
        rest.remove_prefix(end + 1);
    }
    return true;
}

}

/**
 * @brief Drop descriptor references before engine and directory references.
 */
MountTree::~MountTree() {
    const int saved = errno;
    for (const auto& [fd, file] : descriptors_) {
        if (file.volume_) {
            (void)file.volume_->Close(file.local_);
        }
    }
    for (const auto& entry : sessions_) {
        delete entry.second;
    }
    if (catalog_) {
        catalog_->Unpin();
    }
    errno = saved;
}

/**
 * @brief Keep even an empty directory open through the lifetime of this view.
 * @param directory Multi-workspace owner.
 * @return Zero or minus one with errno.
 */
int MountTree::Bind(Dev::WorkspaceVolume& directory) {
    return Result(single_ || catalog_ ? EBUSY : Detail::WorkspaceCatalog::Pin(directory, catalog_));
}

/**
 * @brief Translate a non-root name into its engine and absolute child path.
 * @param path Absolute input.
 * @param local Child path.
 * @param id Stable stream identity.
 * @param editing Require a descendant path for a namespace mutation.
 * @return Pinned workspace or null with errno.
 */
Volume*
MountTree::Locate(const std::string& path, std::string& local, std::int64_t& id, bool editing) {
    if (!catalog_ || !Valid(path)) {
        errno = catalog_ ? EINVAL : EBADF;
        return nullptr;
    }
    const auto end = path.find('/', 1);
    local          = end == path.npos ? "/" : path.substr(end);
    if (path == "/" || (editing && local == "/")) {
        errno = EROFS;
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    if (Result(catalog_->Access(path.substr(1, end - 1), id, sessions_, wal_)) < 0) {
        return nullptr;
    }
    return sessions_.find(id)->second;
}

/**
 * @brief Avoid collisions between identical local file birth revisions.
 * @param id Stable stream identity.
 * @param info Metadata returned to the host.
 * @return Zero or minus one with errno.
 */
int MountTree::Identify(std::int64_t id, Version& info) {
    std::lock_guard lock(mutex_);
    const auto      key = std::make_pair(id, info.identity_);
    info.identity_ =
        inodes_.try_emplace(key, static_cast<std::int64_t>(inodes_.size()) + 2).first->second;
    return 0;
}

/**
 * @brief Avoid opening every child when enumerating the aggregate root.
 * @param path Mount path.
 * @param info Output metadata.
 * @return Zero or minus one with errno.
 */
int MountTree::Stat(const std::string& path, Version& info) {
    if (single_) {
        return single_->Stat(path, info);
    }
    if (!catalog_ || !Valid(path)) {
        return Result(catalog_ ? EINVAL : EBADF);
    }
    std::int64_t id  = 0;
    const auto   end = path.find('/', 1);
    if (end == path.npos || end + 1 == path.size()) {
        info           = {};
        info.identity_ = 1;
        info.version_ = info.time_ = catalog_->Revision();
        info.mode_                 = 0040555;
        if (path == "/") {
            return 0;
        }
        if (Result(catalog_->Lookup(path.substr(1, end - 1), id)) < 0) {
            return -1;
        }
        info.mode_ = 0040755;
        return Identify(id, info);
    }
    std::string local;
    auto*       child = Locate(path, local, id, false);
    return child && child->Stat(local, info) == 0 ? Identify(id, info) : -1;
}

/**
 * @brief List names at the root and ordinary directory entries below it.
 * @param path Absolute directory path.
 * @param names Output entry names.
 * @return Zero or minus one with errno.
 */
int MountTree::Readdir(const std::string& path, std::vector<std::string>& names) {
    if (single_) {
        return single_->Readdir(path, names);
    }
    if (path == "/") {
        return Result(catalog_ ? catalog_->List(names) : EBADF);
    }
    std::int64_t id = 0;
    std::string  local;
    auto*        child = Locate(path, local, id, false);
    return child ? child->Readdir(local, names) : -1;
}

/**
 * @brief Keep both endpoint names within one filesystem.
 * @param from Source path.
 * @param to Destination path.
 * @return Zero or minus one with errno.
 */
int MountTree::Rename(const std::string& from, const std::string& to) {
    if (single_) {
        return Changed(0, single_->Rename(from, to));
    }
    if (!Valid(from) || !Valid(to)) {
        return Result(EINVAL);
    }
    const auto a = from.find('/', 1);
    const auto b = to.find('/', 1);
    if (a == from.npos || b == to.npos || a + 1 == from.size() || b + 1 == to.size()) {
        return Result(EROFS);
    }
    if (from.compare(1, a - 1, to, 1, b - 1)) {
        return Result(EXDEV);
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(from, local, id, true);
    return child ? Changed(id, child->Rename(local, to.substr(b))) : -1;
}

/**
 * @brief Assign a mount-local descriptor without changing child descriptor semantics.
 * @param path Absolute name.
 * @param flags Access and create policy.
 * @param mode Permissions for a new file.
 * @return Descriptor or minus one with errno.
 */
int MountTree::Open(const std::string& path, int flags, int mode) {
    if (single_) {
        const auto fd = single_->Open(path, flags, mode);
        return (flags & (O_CREAT | O_TRUNC)) ? Changed(0, fd) : fd;
    }
    MountedFile file;
    const bool  editing = flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND);
    if (path == "/") {
        if (!catalog_ || editing) {
            return Result(catalog_ ? EROFS : EBADF);
        }
    } else {
        std::string local;
        file.volume_ = Locate(path, local, file.workspace_, editing);
        if (!file.volume_) {
            return -1;
        }
        file.local_ = file.volume_->Open(local, flags, mode);
        if (file.local_ < 0) {
            return -1;
        }
        if (flags & (O_CREAT | O_TRUNC)) {
            Changed(file.workspace_, file.local_);
        }
    }
    std::unique_lock lock(mutex_);
    if (next_ == INT_MAX) {
        lock.unlock();
        if (file.volume_) {
            (void)file.volume_->Close(file.local_);
        }
        return Result(EMFILE);
    }
    descriptors_.emplace(next_, file);
    return next_++;
}

/**
 * @brief Resolve one mount-local descriptor.
 * @param fd Descriptor from Open.
 * @param file Output routing information.
 * @param remove Erase the entry for close.
 * @return True if found, false with errno otherwise.
 */
bool MountTree::Find(int fd, MountedFile& file, bool remove) {
    std::lock_guard lock(mutex_);
    const auto      it = descriptors_.find(fd);
    if (it == descriptors_.end()) {
        errno = EBADF;
        return false;
    }
    file = it->second;
    if (remove) {
        descriptors_.erase(it);
    }
    return true;
}

/**
 * @brief Remove a descriptor before releasing its local handle.
 * @param fd Mount descriptor.
 * @return Zero or minus one with errno.
 */
int MountTree::Close(int fd) {
    if (single_) {
        return single_->Close(fd);
    }
    MountedFile file;
    if (!Find(fd, file, true)) {
        return -1;
    }
    return file.volume_ ? file.volume_->Close(file.local_) : 0;
}

/**
 * @brief Return workspace-scoped identities for open handles as for paths.
 * @param fd Mount descriptor.
 * @param info Output attributes.
 * @return Zero or minus one with errno.
 */
int MountTree::Fstat(int fd, Version& info) {
    if (single_) {
        return single_->Fstat(fd, info);
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    if (!file.volume_) {
        return Stat("/", info);
    }
    return file.volume_->Fstat(file.local_, info) == 0 ? Identify(file.workspace_, info) : -1;
}

/**
 * @brief Derive the current name of the open workspace and file.
 * @param fd Mount descriptor.
 * @param path Output mount-relative name.
 * @return Zero or minus one with errno.
 */
int MountTree::Path(int fd, std::string& path) {
    if (single_) {
        return single_->Path(fd, path);
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    if (!file.volume_) {
        path = "/";
        return 0;
    }
    std::string name, local;
    if (file.volume_->Path(file.local_, local) < 0 ||
        Result(catalog_->Name(file.workspace_, name)) < 0) {
        return -1;
    }
    path = "/" + name;
    if (local != "/") {
        path += local;
    }
    return 0;
}

/**
 * @brief Synchronize a workspace after a protocol-level synchronous mutation.
 * @param path Modified entry, possibly already removed or renamed.
 * @return Zero or minus one with errno.
 */
int MountTree::FlushChanges(const std::string& path) {
    if (single_) {
        return single_->Flush();
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(path, local, id, true);
    return child ? child->Flush() : -1;
}

/**
 * @brief Flush every opened child even if an earlier flush failed.
 * @return Zero or minus one with the first error.
 */
int MountTree::Flush() {
    if (single_) {
        return single_->Flush();
    }
    std::vector<Volume*> children;
    {
        std::lock_guard lock(mutex_);
        for (const auto& entry : sessions_) {
            children.push_back(entry.second);
        }
    }
    int error = 0;
    for (auto* child : children) {
        if (child->Flush() < 0 && !error) {
            error = errno;
        }
    }
    return Result(error);
}

/**
 * @brief Report default host geometry for the synthetic root.
 * @param options Output geometry.
 * @return Zero or minus one with errno.
 */
int MountTree::Settings(Options& options) {
    if (single_) {
        return single_->Settings(options);
    }
    options = Options{};
    return Result(catalog_ ? 0 : EBADF);
}

/**
 * @brief Count the shared host capacity only once.
 * @param bytes Free bytes.
 * @param files File count allowance.
 * @return Zero or minus one with errno.
 */
int MountTree::Capacity(std::int64_t& bytes, std::int64_t& files) {
    if (single_) {
        return single_->Capacity(bytes, files);
    }
    files = Options{}.max_files_;
    return catalog_ ? catalog_->Available(bytes) : Result(EBADF);
}

/**
 * @brief Create a child directory.
 * @param path Absolute mount path.
 * @param mode Initial permissions.
 * @return Zero or minus one with errno.
 */
int MountTree::Mkdir(const std::string& path, int mode) {
    if (single_) {
        return Changed(0, single_->Mkdir(path, mode));
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(path, local, id, true);
    return child ? Changed(id, child->Mkdir(local, mode)) : -1;
}

/**
 * @brief Remove an empty child directory.
 * @param path Absolute mount path.
 * @return Zero or minus one with errno.
 */
int MountTree::Rmdir(const std::string& path) {
    if (single_) {
        return Changed(0, single_->Rmdir(path));
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(path, local, id, true);
    return child ? Changed(id, child->Rmdir(local)) : -1;
}

/**
 * @brief Remove one child file.
 * @param path Absolute mount path.
 * @return Zero or minus one with errno.
 */
int MountTree::Unlink(const std::string& path) {
    if (single_) {
        return Changed(0, single_->Unlink(path));
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(path, local, id, true);
    return child ? Changed(id, child->Unlink(local)) : -1;
}

/**
 * @brief Set the length of a named file.
 * @param path Absolute mount path.
 * @param size New logical length.
 * @return Zero or minus one with errno.
 */
int MountTree::Truncate(const std::string& path, std::int64_t size) {
    if (single_) {
        return Changed(0, single_->Truncate(path, size));
    }
    std::string  local;
    std::int64_t id    = 0;
    auto*        child = Locate(path, local, id, true);
    return child ? Changed(id, child->Truncate(local, size)) : -1;
}

/**
 * @brief Set the length of an opened file.
 * @param fd Mount descriptor.
 * @param size New logical length.
 * @return Zero or minus one with errno.
 */
int MountTree::Ftruncate(int fd, std::int64_t size) {
    if (single_) {
        return Changed(0, single_->Ftruncate(fd, size));
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    return file.volume_ ? Changed(file.workspace_, file.volume_->Ftruncate(file.local_, size))
                        : Result(EISDIR);
}

/**
 * @brief Synchronize an open file.
 * @param fd Mount descriptor.
 * @return Zero or minus one with errno.
 */
int MountTree::Fsync(int fd) {
    if (single_) {
        return single_->Fsync(fd);
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    return file.volume_ ? file.volume_->Fsync(file.local_) : 0;
}

/**
 * @brief Read at an explicit position.
 * @param fd Mount descriptor.
 * @param buffer Data buffer for this transfer.
 * @param count Buffer length in bytes.
 * @param offset File position in bytes.
 * @return Bytes transferred or minus one with errno.
 */
std::int64_t MountTree::Pread(int fd, void* buffer, std::size_t count, std::int64_t offset) {
    if (single_) {
        return single_->Pread(fd, buffer, count, offset);
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    return file.volume_ ? file.volume_->Pread(file.local_, buffer, count, offset) : Result(EISDIR);
}

/**
 * @brief Write at an explicit position.
 * @param fd Mount descriptor.
 * @param buffer Data buffer for this transfer.
 * @param count Buffer length in bytes.
 * @param offset File position in bytes.
 * @return Bytes transferred or minus one with errno.
 */
std::int64_t MountTree::Pwrite(int fd, const void* buffer, std::size_t count, std::int64_t offset) {
    if (single_) {
        return Changed(0, single_->Pwrite(fd, buffer, count, offset));
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    return file.volume_
               ? Changed(file.workspace_, file.volume_->Pwrite(file.local_, buffer, count, offset))
               : Result(EISDIR);
}

/**
 * @brief Write at the descriptor position.
 * @param fd Mount descriptor.
 * @param buffer Data buffer for this transfer.
 * @param count Buffer length in bytes.
 * @return Bytes transferred or minus one with errno.
 */
std::int64_t MountTree::Write(int fd, const void* buffer, std::size_t count) {
    if (single_) {
        return Changed(0, single_->Write(fd, buffer, count));
    }
    MountedFile file;
    if (!Find(fd, file)) {
        return -1;
    }
    return file.volume_ ? Changed(file.workspace_, file.volume_->Write(file.local_, buffer, count))
                        : Result(EISDIR);
}

}
