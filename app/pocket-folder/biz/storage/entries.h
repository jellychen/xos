/**
 * @file entries.h
 * @brief Applies live workspace edits without silently replacing another file.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_ENTRIES_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_ENTRIES_H

#include "mount.h"
#include <filesystem>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Create a new text file without replacing an existing entry.
 * @param workspace Live workspace.
 * @param path Destination inside the workspace.
 * @param text UTF-8 content.
 * @return Result of the exclusive write.
 */
[[nodiscard]] Status
CreateText(Workspace& workspace, const std::string& path, std::string_view text);

/**
 * @brief Rename a live entry only if the target is vacant.
 * @param workspace Live workspace.
 * @param from Absolute source path.
 * @param to New absolute path.
 * @return Result of the namespace change.
 */
[[nodiscard]] Status
RenameEntry(Workspace& workspace, const std::string& from, const std::string& to);

/**
 * @brief Import a host file in chunks with exclusive creation and rollback on failure.
 * @param workspace Live workspace.
 * @param source Host file.
 * @param destination New workspace path.
 * @return Import status.
 */
[[nodiscard]] Status ImportFile(
    Workspace&                   workspace,
    const std::filesystem::path& source,
    const std::string&           destination);

/**
 * @brief Export live data to a new host file, preserving existing destinations.
 * @param workspace Live workspace.
 * @param path Source path.
 * @param destination Fresh host path.
 * @return Copy and close status.
 */
[[nodiscard]] Status
ExportLive(Workspace& workspace, const std::string& path, const std::filesystem::path& destination);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_ENTRIES_H
