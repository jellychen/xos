/**
 * @file search.h
 * @brief Declares the workspace search implementation.
 */

#ifndef XOS_WORKSPACE_SEARCH_H
#define XOS_WORKSPACE_SEARCH_H

#include "workspace.h"

namespace XOS::Detail {

/**
 * @brief Prune hidden and deep branches before opening children.
 * @param space Workspace bound for the duration of traversal.
 * @param path Relative starting directory.
 * @param options Borrowed selection rules.
 * @return Sorted page or a validation or traversal error.
 * @throws std::bad_alloc If traversal or result storage cannot be allocated.
 */
[[nodiscard]] Workspace::Result<std::vector<WorkspaceFileInfo>> SearchEntries(
    const Workspace&              space,
    const Workspace::Path&        path,
    const WorkspaceSearchOptions& options);

}

#endif
