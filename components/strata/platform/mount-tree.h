/**
 * @file mount-tree.h
 * @brief Host-facing namespace over a single workspace or an entire physical volume.
 */

#ifndef STRATA_PLATFORM_MOUNT_TREE_H
#define STRATA_PLATFORM_MOUNT_TREE_H

#include "../fs/workspace-volume.h"
#include "mount-changes.h"

#include <map>
#include <mutex>

namespace XOS::Strata::Platform {

/**
 * @brief Mount-local descriptor bound to a stable workspace identity.
 */
struct MountedFile {
    Volume*      volume_    = nullptr;
    std::int64_t workspace_ = 0;
    int          local_     = -1;
};

/**
 * @brief Route callbacks without holding a mount lock across ordinary workspace I/O.
 */
class MountTree {
public:

    /**
     * @brief Bind a single live engine or prepare for Bind.
     * @param volume Borrowed engine or null for the aggregate view.
     * @param changes Optional observer owned by the surrounding mount session.
     */
    explicit MountTree(Volume* volume, MountChanges* changes = nullptr) noexcept
        : changes_(changes), single_(volume) {
    }

    /**
     * @brief Close leftover host descriptors before releasing pinned engines.
     */
    ~MountTree();

    /**
     * @brief Pin an open directory including the empty case.
     * @param directory Public catalog owner.
     * @return Zero or minus one with errno.
     */
    int Bind(Dev::WorkspaceVolume& directory);

    /**
     * @brief Allow ordinary host writes to append recoverable WAL records until sync.
     * @details Called before the first callback. Never changes an existing engine
     * or the durability of an explicit flush. Synchronous protocols must flush
     * their namespace changes before acknowledging them.
     */
    void EnableGroupedWal() noexcept {
        wal_ = true;
    }

    /**
     * @brief Check whether a host directory can change through the directory API.
     * @return True when serving multiple workspaces.
     */
    bool Multiple() const noexcept {
        return catalog_ != nullptr;
    }

    /**
     * @brief Return synthetic directory or actual workspace attributes.
     * @param path Mount-relative absolute path.
     * @param info Output metadata.
     * @return Zero or minus one with errno.
     */
    int Stat(const std::string& path, Version& info);

    /**
     * @brief Read the live workspace directory or a local folder.
     * @param path Mount-relative absolute path.
     * @param names Output entry names.
     * @return Zero or minus one with errno.
     */
    int Readdir(const std::string& path, std::vector<std::string>& names);

    /**
     * @brief Translate a new local descriptor to the mount namespace.
     * @param path Mount-relative absolute path.
     * @param flags POSIX access and creation flags.
     * @param mode Creation permissions.
     * @return Descriptor or minus one with errno.
     */
    int Open(const std::string& path, int flags, int mode = 0644);

    /**
     * @brief Return attributes for an open object.
     * @param fd Mount descriptor.
     * @param info Output metadata.
     * @return Zero or minus one with errno.
     */
    int Fstat(int fd, Version& info);

    /**
     * @brief Resolve a descriptor after workspace and file renames.
     * @param fd Mount descriptor.
     * @param path Output absolute path.
     * @return Zero or minus one with errno.
     */
    int Path(int fd, std::string& path);

    /**
     * @brief Release one descriptor.
     * @param fd Mount descriptor.
     * @return Zero or minus one with errno.
     */
    int Close(int fd);

    /**
     * @brief Move only within the same child filesystem.
     * @param from Existing path.
     * @param to Destination path.
     * @return Zero or minus one with errno.
     */
    int Rename(const std::string& from, const std::string& to);

    /**
     * @brief Run a compound host mutation in exactly one workspace transaction.
     * @param path Non-root path to translate.
     * @param action Callback receiving the engine and translated path.
     * @return Transaction status.
     */
    template <class Action>
    int Batch(const std::string& path, const Action& action) {
        if (single_) {
            return Changed(0, single_->Batch([&](Volume& child) { return action(child, path); }));
        }
        std::int64_t id = 0;
        std::string  local;
        auto*        child = Locate(path, local, id, true);
        return child ? Changed(
                           id, child->Batch([&](Volume& volume) { return action(volume, local); }))
                     : -1;
    }

    /**
     * @brief Force outstanding writes on each opened child.
     * @return Zero or minus one with errno.
     */
    int Flush();

    /**
     * @brief Publish a completed namespace operation on its owning workspace only.
     * @param path Either side of a successfully completed same-workspace edit.
     * @return Zero or minus one with errno.
     */
    int FlushChanges(const std::string& path);

    /**
     * @brief Expose geometry for the host's filesystem statistics.
     * @param options Receives the effective settings.
     * @return Zero or minus one with errno.
     */
    int Settings(Options& options);

    /**
     * @brief Query physical free space once.
     * @param bytes Available bytes.
     * @param files Remaining file quota.
     * @return Zero or minus one with errno.
     */
    int Capacity(std::int64_t& bytes, std::int64_t& files);

    /**
     * @brief Create a child directory.
     * @param path Absolute mount path.
     * @param mode Initial permissions.
     * @return Zero or minus one with errno.
     */
    int Mkdir(const std::string& path, int mode = 0755);

    /**
     * @brief Remove an empty child directory.
     * @param path Absolute mount path.
     * @return Zero or minus one with errno.
     */
    int Rmdir(const std::string& path);

    /**
     * @brief Remove one child file.
     * @param path Absolute mount path.
     * @return Zero or minus one with errno.
     */
    int Unlink(const std::string& path);

    /**
     * @brief Set the length of a named file.
     * @param path Absolute mount path.
     * @param size New logical length.
     * @return Zero or minus one with errno.
     */
    int Truncate(const std::string& path, std::int64_t size);

    /**
     * @brief Set the length of an opened file.
     * @param fd Mount descriptor.
     * @param size New logical length.
     * @return Zero or minus one with errno.
     */
    int Ftruncate(int fd, std::int64_t size);

    /**
     * @brief Synchronize an open file.
     * @param fd Mount descriptor.
     * @return Zero or minus one with errno.
     */
    int Fsync(int fd);

    /**
     * @brief Read at an explicit position.
     * @param fd Mount descriptor.
     * @param buffer Data buffer for this transfer.
     * @param count Buffer length in bytes.
     * @param offset File position in bytes.
     * @return Bytes transferred or minus one with errno.
     */
    std::int64_t Pread(int fd, void* buffer, std::size_t count, std::int64_t offset);

    /**
     * @brief Write at an explicit position.
     * @param fd Mount descriptor.
     * @param buffer Data buffer for this transfer.
     * @param count Buffer length in bytes.
     * @param offset File position in bytes.
     * @return Bytes transferred or minus one with errno.
     */
    std::int64_t Pwrite(int fd, const void* buffer, std::size_t count, std::int64_t offset);

    /**
     * @brief Write at the descriptor position.
     * @param fd Mount descriptor.
     * @param buffer Data buffer for this transfer.
     * @param count Buffer length in bytes.
     * @return Bytes transferred or minus one with errno.
     */
    std::int64_t Write(int fd, const void* buffer, std::size_t count);

private:

    /**
     * @brief Publish successful operations after the workspace accepts them.
     * @param id Stable workspace identifier.
     * @param result POSIX operation result, negative on failure.
     * @return The original operation result.
     */
    template <typename T>
    T Changed(std::int64_t id, T result) const noexcept {
        if (changes_ && result >= 0) {
            changes_->Publish(id);
        }
        return result;
    }

    /** @brief Optional lock-free signal, never used for durable versioning. */
    MountChanges* changes_ = nullptr;

    /**
     * @brief Policy for lazily attached workspaces, fixed before serving requests.
     */
    bool wal_ = false;

    /**
     * @brief Resolve a path without allowing an edit to a workspace entry itself.
     * @param path Absolute mount path.
     * @param local Receives the workspace-local path.
     * @param id Receives the stable workspace identifier.
     * @param editing Require a descendant of the workspace root.
     * @return Pinned child or null with errno.
     */
    Volume* Locate(const std::string& path, std::string& local, std::int64_t& id, bool editing);

    /**
     * @brief Resolve a descriptor under the registry mutex.
     * @param fd Mount descriptor.
     * @param file Output handle.
     * @param remove Remove the registered mapping for close.
     * @return True if found.
     */
    bool Find(int fd, MountedFile& file, bool remove = false);

    /**
     * @brief Map a child file identity to a unique mount-local inode.
     * @param id Stable workspace identity.
     * @param info Child metadata to translate.
     * @return Zero or minus one with errno.
     */
    int Identify(std::int64_t id, Version& info);

    /**
     * @brief Child sessions remain pinned through the last driver callback.
     */
    Volume*                                                       single_  = nullptr;
    Detail::WorkspaceCatalog*                                     catalog_ = nullptr;
    std::mutex                                                    mutex_;
    std::map<std::int64_t, Volume*>                               sessions_;
    std::map<int, MountedFile>                                    descriptors_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> inodes_;
    int                                                           next_ = 3;
};

}

#endif
