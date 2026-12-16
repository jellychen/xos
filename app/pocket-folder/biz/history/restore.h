/**
 * @file restore.h
 * @brief Revalidate a whole-workspace restore before publishing a backup or switching views.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_RESTORE_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_RESTORE_H

#include "../storage/mount.h"

namespace XOS::PocketFolder {

/**
 * @brief Immutable choices and observed state for a restore confirmation.
 */
struct RestorePlan {
    /**
     * @brief Retained target, scoped to the selected workspace.
     */
    std::int64_t version_ = 0;

    /**
     * @brief Whether the working tree differs from its saved baseline.
     */
    bool changed_ = false;

    /**
     * @brief Save pending work first when the user requested a backup.
     */
    bool backup_ = false;

    /**
     * @brief Protect all retained versions when a backup would evict one.
     */
    bool full_ = false;
};

/**
 * @brief Read the target, pending changes and available backup slots under a workspace lease.
 * @param space Workspace borrowed from the active disk.
 * @param plan Requested version and backup policy, updated with current state.
 * @return SUCCESS when the target exists or a storage error.
 */
[[nodiscard]] Status InspectRestore(Workspace& space, RestorePlan& plan);

/**
 * @brief Recheck the confirmation and switch views without silently pruning saved versions.
 * @param space Same workspace from which the confirmation was built.
 * @param plan User-confirmed state.
 * @param label Localized title for an optional safety snapshot.
 * @return CONFLICT on stale confirmation, otherwise the operation result.
 */
[[nodiscard]] Status
RestoreVersion(Workspace& space, const RestorePlan& plan, const std::string& label);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_RESTORE_H
