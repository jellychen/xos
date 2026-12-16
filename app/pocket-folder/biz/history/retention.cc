/**
 * @file retention.cc
 * @brief Recheck the affected version set before changing retention.
 */

#include "retention.h"

namespace XOS::PocketFolder {

/**
 * @brief Capture the current limit and version set without copying notes into the dialog.
 * @param space Active workspace.
 * @param plan Replaced on success.
 * @return Catalog read status.
 */
Status InspectRetention(Workspace& space, RetentionPlan& plan) {
    std::int64_t limit  = 0;
    auto         status = space.GetRetention(limit);
    if (status != Status::SUCCESS) {
        return status;
    }
    std::vector<Strata::Snapshot> snapshots;
    status = space.GetVersions(snapshots);
    if (status != Status::SUCCESS) {
        return status;
    }
    plan.limit_ = limit;
    plan.versions_.clear();
    plan.versions_.reserve(snapshots.size());
    for (const auto& snapshot : snapshots) {
        plan.versions_.push_back(snapshot.version_);
    }
    return Status::SUCCESS;
}

/**
 * @brief Check the observed history again immediately before applying a new limit.
 * @param space Workspace that supplied the original confirmation.
 * @param plan Saved version identifiers and previous limit.
 * @param limit Requested positive limit.
 * @param confirmed Whether the user accepted removal for this exact value.
 * @return CONFLICT for stale or unconfirmed loss, otherwise the workspace result.
 */
Status
ApplyRetention(Workspace& space, const RetentionPlan& plan, std::int64_t limit, bool confirmed) {
    if (limit <= 0) {
        return Status::INVALID_ARGUMENT;
    }
    if (plan.Excess(limit) && !confirmed) {
        return Status::CONFLICT;
    }
    RetentionPlan current;
    const auto    status = InspectRetention(space, current);
    if (status != Status::SUCCESS) {
        return status;
    }
    if (current.limit_ != plan.limit_ || current.versions_ != plan.versions_) {
        return Status::CONFLICT;
    }
    return limit == plan.limit_ ? Status::SUCCESS : space.SetRetention(limit);
}

}  // namespace XOS::PocketFolder
