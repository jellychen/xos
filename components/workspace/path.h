/**
 * @file path.h
 * @brief Shares the workspace path checks used by file and directory operations.
 */

#ifndef XOS_WORKSPACE_PATH_H
#define XOS_WORKSPACE_PATH_H

#include "workspace.h"

namespace XOS::Detail {

/**
 * @brief Select whether a caller can act on the directory entry itself.
 */
enum class WorkspaceAccess {
    /**
     * @brief Require an ordinary file, directory or missing entry.
     */
    CONTENT,

    /**
     * @brief Permit inspection and unlinking of the last component without following it.
     */
    ENTRY,
};

/**
 * @brief Carries a checked absolute name and the last observed entry type.
 */
struct WorkspacePath {
    /**
     * @brief Absolute host name with redundant separators and dots removed.
     */
    Workspace::Path absolute_;

    /**
     * @brief Type observed without following the last component.
     */
    std::filesystem::file_type type_;
};

/**
 * @brief Validate the current binding and each relative component before use.
 * @param space Workspace with the expected directory identity.
 * @param path Native workspace-relative path.
 * @param access Whether the caller operates on contents or the directory entry.
 * @return Owned absolute name and kind, or a validation or lookup error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] Workspace::Result<WorkspacePath> ResolveWorkspacePath(
    const Workspace&       space,
    const Workspace::Path& path,
    WorkspaceAccess        access = WorkspaceAccess::CONTENT);

}

#endif
