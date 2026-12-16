/**
 * @file save-plan.h
 * @brief Freeze the workspace identities and retention effects shown in a save dialog.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_SAVE_PLAN_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_SAVE_PLAN_H

#include "retention.h"
#include "../storage/disk.h"

namespace XOS::PocketFolder {

/**
 * @brief One independent version in a disk-wide save request.
 */
struct SaveTarget {
    /**
     * @brief Catalog name at the time of the prompt.
     */
    std::string name_;
    /**
     * @brief Stable disk and workspace identity.
     */
    std::string scope_;
    /**
     * @brief Current history covered by this confirmation.
     */
    RetentionPlan retention_;

    /**
     * @brief Determine whether the next save evicts a retained version.
     * @return True if there is no unused slot.
     */
    [[nodiscard]] bool Prunes() const noexcept {
        return retention_.limit_ > 0 &&
               retention_.versions_.size() >= static_cast<std::size_t>(retention_.limit_);
    }
};

/**
 * @brief Check the live change flag and capture the retention state.
 * @param disk Current open disk.
 * @param name Workspace to check.
 * @param changedOnly Skip clean workspaces when saving the entire disk.
 * @param targets Receives a target for each eligible workspace.
 * @return Inspection status. A clean workspace is not a failure.
 */
[[nodiscard]] Status
PlanSave(Disk& disk, const std::string& name, bool changedOnly, std::vector<SaveTarget>& targets);

/**
 * @brief Save only if the identity and retention decision still match the prompt.
 * @param disk Original disk.
 * @param target One entry from PlanSave.
 * @param note Full UTF-8 log. The optional legacy title remains empty.
 * @return Publication result including NO_CHANGES.
 */
[[nodiscard]] Status PublishSave(Disk& disk, const SaveTarget& target, const std::string& note);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_SAVE_PLAN_H
