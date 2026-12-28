/**
 * @file batch-request.h
 * @brief Specifies one transfer or removal in an ordered batch.
 */

#ifndef XOS_WORKSPACE_BATCH_REQUEST_H
#define XOS_WORKSPACE_BATCH_REQUEST_H

#include <filesystem>

namespace XOS {

/**
 * @brief Select the treatment of an existing destination.
 */
enum class WorkspaceConflict {
    /**
     * @brief Report file_exists.
     */
    FAIL,

    /**
     * @brief Leave both entries unchanged.
     */
    SKIP,

    /**
     * @brief Replace an ordinary file with another ordinary file.
     */
    OVERWRITE,

    /**
     * @brief Select a free numbered sibling.
     */
    AUTO_RENAME,

    /**
     * @brief Combine directory trees on copy, refusing conflicting files.
     */
    MERGE,
};

/**
 * @brief Select one operation in an ordered batch.
 */
enum class WorkspaceOperation {
    /**
     * @brief Copy a file or directory.
     */
    COPY,

    /**
     * @brief Rename a file or directory.
     */
    MOVE,

    /**
     * @brief Delete a named entry.
     */
    REMOVE,
};

/**
 * @brief Specifies one transfer or removal in an ordered batch.
 */
struct WorkspaceBatchRequest {
    /**
     * @brief Operation to perform.
     */
    WorkspaceOperation operation_ = WorkspaceOperation::COPY;

    /**
     * @brief Existing workspace-relative source.
     */
    std::filesystem::path source_;

    /**
     * @brief Target for transfers. Leave empty for deletion.
     */
    std::filesystem::path destination_;

    /**
     * @brief How to handle an existing transfer target.
     */
    WorkspaceConflict conflict_ = WorkspaceConflict::FAIL;

    /**
     * @brief Allow deleting a nonempty directory. Ignored for transfers.
     */
    bool recursive_ = false;
};

}

#endif
