/**
 * @file desktop-folder.h
 * @brief Own a normal Finder directory backed by one privately mounted volume.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_DESKTOP_FOLDER_H
#define APP_POCKET_FOLDER_PLATFORM_DESKTOP_FOLDER_H

#include <components/strata/fs/dev.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Publish read-only workspace entries without copying their file contents.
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
     * @brief Synchronize only catalog entries added or removed by the app.
     * @param names Exact workspace names in the current volume.
     * @return Failure on a conflicting or unrepresentable entry.
     */
    [[nodiscard]] Strata::Dev::Status Update(const std::vector<std::string>& names);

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
