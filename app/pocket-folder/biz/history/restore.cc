/**
 * @file restore.cc
 * @brief Keep restore validation independent of presentation and dialog lifetime.
 */

#include "restore.h"
#include "version-log.h"

#include <algorithm>

namespace XOS::PocketFolder {

/**
 * @brief Read the target, pending changes and available backup slots under a workspace lease.
 * @param space Workspace borrowed from the active disk.
 * @param plan Requested version and backup policy, updated with current state.
 * @return SUCCESS when the target exists or a storage error.
 */
Status InspectRestore(Workspace& space, RestorePlan& plan) {
    std::vector<Strata::Snapshot> versions;
    auto                          status = space.GetVersions(versions);
    if (status != Status::SUCCESS) {
        return status;
    }
    if (std::none_of(versions.begin(), versions.end(), [&](const auto& item) {
            return item.version_ == plan.version_;
        })) {
        return Status::NOT_FOUND;
    }

    plan.full_ = false;
    status     = space.HasChanges(plan.changed_);
    if (status != Status::SUCCESS || !plan.backup_ || !plan.changed_) {
        return status;
    }
    std::int64_t limit = 0;
    status             = space.GetRetention(limit);
    plan.full_         = status == Status::SUCCESS && limit > 0 &&
                         versions.size() >= static_cast<std::size_t>(limit);
    return status;
}

/**
 * @brief Recheck the confirmation and switch views without silently pruning saved versions.
 * @param space Same workspace from which the confirmation was built.
 * @param plan User-confirmed state.
 * @param label Localized title for an optional safety snapshot.
 * @return CONFLICT on stale confirmation, otherwise the operation result.
 */
Status RestoreVersion(Workspace& space, const RestorePlan& plan, const std::string& label) {
    auto current = plan;
    auto status  = InspectRestore(space, current);
    if (status != Status::SUCCESS) {
        return status;
    }
    if (plan.full_ || current.full_ || current.changed_ != plan.changed_) {
        return Status::CONFLICT;
    }
    if (plan.backup_ && plan.changed_) {
        status = SaveVersion(space, label, "");
        if (status != Status::SUCCESS) {
            return status;
        }
    }
    return space.Rollback(plan.version_);
}

}  // namespace XOS::PocketFolder
