/**
 * @file change-type.h
 * @brief Describe one path in a comparison of two retained snapshots.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_CHANGE_TYPE_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_CHANGE_TYPE_H

namespace XOS::PocketFolder {

/**
 * @brief Change relative to the requested baseline, including reversed comparisons.
 */
enum class ChangeKind : unsigned char {
    /**
     * @brief Present only in the target.
     */
    ADDED,
    /**
     * @brief Present at both endpoints with different contents or metadata.
     */
    MODIFIED,
    /**
     * @brief Present only in the baseline.
     */
    DELETED
};

/**
 * @brief Minimal metadata for a recycled change row.
 */
struct ChangeType {
    /**
     * @brief Direction of the change.
     */
    ChangeKind kind_;
    /**
     * @brief Directory at the target, or at the baseline for removed paths.
     */
    bool folder_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_CHANGE_TYPE_H
