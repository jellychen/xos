/**
 * @file preview.h
 * @brief Bound preview memory independently of the logical file size.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_PREVIEW_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_PREVIEW_H

#include "directory.h"

namespace XOS::PocketFolder {

/**
 * @brief Read preview bytes from only the requested live or retained file.
 * @param workspace Borrowed during a directory read.
 * @param path Absolute name at the requested revision.
 * @param version Immutable snapshot or zero for the current workspace.
 * @param limit Byte ceiling, including for a growing live file.
 * @param bytes Receives the complete file, empty on failure.
 * @return SUCCESS, TOO_LARGE or the storage error.
 */
[[nodiscard]] Status PreviewBytes(
    Workspace&                  workspace,
    const std::string&          path,
    std::int64_t                version,
    std::size_t                 limit,
    std::vector<unsigned char>& bytes);

/**
 * @brief Read only the beginning of a live or historical document for the inspector.
 * @param workspace Workspace borrowed from the active directory.
 * @param path Absolute file path in this workspace.
 * @param version Snapshot identifier or zero for live content.
 * @param bytes Receives a bounded prefix and one byte of lookahead for UTF-8 truncation.
 * @return Read status, with no partial bytes on failure.
 */
[[nodiscard]] Status PreviewPrefix(
    Workspace&                  workspace,
    const std::string&          path,
    std::int64_t                version,
    std::vector<unsigned char>& bytes);

/**
 * @brief Follow the identity visible at a specific snapshot, including earlier names.
 * @param workspace Borrowed during a directory read.
 * @param path Absolute file name.
 * @param version Snapshot to anchor identity, zero for live.
 * @param records Receives newest-first matches for this identity.
 * @return SUCCESS or a storage error. An unsaved file may return NOT_FOUND.
 */
[[nodiscard]] Status FileRecords(
    Workspace&                        workspace,
    const std::string&                path,
    std::int64_t                      version,
    std::vector<Strata::FileVersion>& records);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_PREVIEW_H
