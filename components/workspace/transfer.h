/**
 * @file transfer.h
 * @brief Shares file and directory collision policies across individual and batch transfers.
 */

#ifndef XOS_WORKSPACE_TRANSFER_H
#define XOS_WORKSPACE_TRANSFER_H

#include "workspace.h"

namespace XOS::Detail {

/**
 * @brief Apply a collision policy to a checked transfer.
 * @param space Workspace holding both names.
 * @param request File or directory copy or move operation.
 * @param required Required source kind, or none to allow either.
 * @return Final relative path, an empty path for a skip, or the first error.
 * @throws std::bad_alloc If storage allocation fails.
 */
[[nodiscard]] Workspace::Result<Workspace::Path> TransferEntry(
    const Workspace&             space,
    const WorkspaceBatchRequest& request,
    std::filesystem::file_type   required);

}

#endif
