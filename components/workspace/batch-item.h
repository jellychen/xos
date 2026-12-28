/**
 * @file batch-item.h
 * @brief Reports a completed, skipped or failed operation at its input index.
 */

#ifndef XOS_WORKSPACE_BATCH_ITEM_H
#define XOS_WORKSPACE_BATCH_ITEM_H

#include <filesystem>
#include <system_error>

namespace XOS {

/**
 * @brief Reports a completed, skipped or failed operation at its input index.
 */
struct WorkspaceBatchItem {
    /**
     * @brief Final relative name, including automatic renaming, or the requested name on failure.
     */
    std::filesystem::path path_;

    /**
     * @brief True for an intentionally skipped collision or missing deletion target.
     */
    bool skipped_ = false;

    /**
     * @brief First failure for this operation, empty on success.
     */
    std::error_code error_;
};

}

#endif
