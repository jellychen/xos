/**
 * @file desktop-folder.h
 * @brief Own a normal Finder directory backed by one privately mounted volume.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_DESKTOP_FOLDER_H
#define APP_POCKET_FOLDER_PLATFORM_DESKTOP_FOLDER_H

#include <components/strata/fs/dev.h>
#include <chrono>
#include <filesystem>
#include <future>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Protect workspace links while admitting new Finder folders into the volume.
 */
class DesktopFolder final {
public:

    /**
     * @brief Start with no reserved directories.
     */
    DesktopFolder() = default;

    /**
     * @brief Remove only this session's unmodified links after the driver has exited.
     */
    ~DesktopFolder();

    DesktopFolder(const DesktopFolder&)            = delete;
    DesktopFolder& operator=(const DesktopFolder&) = delete;

    /**
     * @brief Open an existing desktop reservation and allocate a private driver target.
     * @param root User-facing folder.
     * @param identity Original directory identity captured at creation.
     * @return SUCCESS when both locations are ready.
     */
    [[nodiscard]] Strata::Dev::Status Prepare(
        const std::filesystem::path& root,
        const std::string&           identity);

    /**
     * @brief Reconcile catalog links and hide the private workspace used during a copy.
     * @param names Exact workspace names in the current volume.
     * @return Failure on a conflicting or unrepresentable entry.
     */
    [[nodiscard]] Strata::Dev::Status Update(std::vector<std::string>& names);

    /**
     * @brief Check for settled local folders and collect one asynchronous import.
     * @param volume Mounted catalog, kept alive until the worker has joined.
     * @param result Receives an error without discarding the source folder.
     * @return True if the application needs to redisplay the catalog or an error.
     */
    [[nodiscard]] bool Poll(Strata::Dev::WorkspaceVolume& volume, Strata::Dev::Status& result);

    /** @brief Keep the catalog and desktop reservation pinned during a copy. */
    [[nodiscard]] bool Importing() const noexcept {
        return worker_.valid();
    }

    /** @brief Check for just-created local folders before accepting a disconnect request. */
    [[nodiscard]] bool Pending();

    /** @brief Consume a completed import's optional desktop backup name. */
    [[nodiscard]] std::string TakeOriginal() {
        return std::exchange(original_, {});
    }

    /**
     * @brief Return the private absolute driver path.
     * @return Canonical mount directory, never published in menus.
     */
    [[nodiscard]] const std::string& Backing() const noexcept {
        return backing_;
    }

private:

    /**
     * @brief Verify a link by inode and exact, unresolved destination.
     * @param name Entry name relative to the open desktop directory.
     * @param inode Link identity obtained at creation.
     * @return True if this process still owns the entry.
     */
    [[nodiscard]] bool Owns(const std::string& name, std::uint64_t inode) const;

    /** @brief Change the delete ACL on one owned link, never its workspace. */
    [[nodiscard]] bool Protect(const std::string& name, std::uint64_t inode, bool lock) const;

    /** @brief Identify real child directories without following aliases into the mount. */
    [[nodiscard]] Strata::Dev::Status Scan(bool drain);

    /** @brief Replace the verified source with a protected link and keep nonempty originals. */
    [[nodiscard]] Strata::Dev::Status Publish(const std::string& name, std::uint64_t inode);

    /** @brief Commit a completed staging workspace or discard just that private copy. */
    [[nodiscard]] Strata::Dev::Status FinishImport(Strata::Dev::WorkspaceVolume& volume);

    /** @brief Name and local inode collected by one directory enumeration. */
    struct Candidate {
        std::string   name_;
        std::uint64_t inode_;
        std::int64_t  modified_ = 0;
    };

    /** @brief Sample the parent on each tick. Enumerate only after a quiet interval. */
    std::chrono::steady_clock::time_point scan_after_{};
    std::chrono::steady_clock::time_point rename_until_{};
    std::int64_t                          modified_ = 0;
    std::vector<Candidate>                waiting_;
    std::map<std::string, std::uint64_t>  rejected_;

    /** @brief A single worker reads anchored files and writes an unlisted staging workspace. */
    Candidate                        active_{};
    std::string                      staging_;
    std::int64_t                     staging_id_ = 0;
    unsigned                         retries_    = 0;
    std::string                      original_;
    std::future<Strata::Dev::Status> worker_;
    Strata::Dev::WorkspaceVolume*    volume_ = nullptr;

    /**
     * @brief Open descriptor pins the original desktop directory against path replacement.
     */
    int directory_ = -1;

    /**
     * @brief Private empty mount reservation and its identity before the mount.
     */
    std::string backing_;
    std::string identity_;

    /**
     * @brief Catalog order and original link inodes.
     */
    std::vector<std::string>             names_;
    std::map<std::string, std::uint64_t> links_;
};

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_DESKTOP_FOLDER_H
