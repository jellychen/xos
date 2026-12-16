/**
 * @file save-plan.cc
 * @brief Guard explicit version saves against stale or unconfirmed history eviction.
 */

#include "save-plan.h"
#include "version-log.h"

namespace XOS::PocketFolder {

/**
 * @brief Inspect the current workspace before presenting the shared log editor.
 * @param disk Open storage session.
 * @param name Catalog key.
 * @param changedOnly Omit clean entries from a multi-workspace request.
 * @param targets Confirmable targets in catalog order.
 * @return First lookup or inspection failure.
 */
Status
PlanSave(Disk& disk, const std::string& name, bool changedOnly, std::vector<SaveTarget>& targets) {
    SaveTarget target{name, disk.Scope(name), {}};
    if (target.scope_.empty()) {
        return Status::CONFLICT;
    }

    bool       include = true;
    const auto status  = disk.Use(name, [&](Workspace& space) {
        if (changedOnly) {
            const auto result = space.HasChanges(include);
            if (result != Status::SUCCESS || !include) {
                return result;
            }
        }
        return InspectRetention(space, target.retention_);
    });
    if (status == Status::SUCCESS && include) {
        targets.push_back(std::move(target));
    }
    return status;
}

/**
 * @brief Match identity and retained IDs again before creating this workspace version.
 * @param disk Storage session.
 * @param target Scope and retention confirmation.
 * @param note Exact text supplied by the user.
 * @return First validation or save error.
 */
Status PublishSave(Disk& disk, const SaveTarget& target, const std::string& note) {
    if (!disk.SameFile() || disk.Scope(target.name_) != target.scope_) {
        return Status::CONFLICT;
    }
    return disk.Use(target.name_, [&](Workspace& space) {
        RetentionPlan current;
        const auto    status = InspectRetention(space, current);
        if (status != Status::SUCCESS) {
            return status;
        }
        if (current.limit_ != target.retention_.limit_ ||
            current.versions_ != target.retention_.versions_) {
            return Status::CONFLICT;
        }
        return SaveVersion(space, {}, note);
    });
}

}  // namespace XOS::PocketFolder
