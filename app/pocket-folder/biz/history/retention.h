/**
 * @file retention.h
 * @brief Capture the saved versions covered by a retention confirmation.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_RETENTION_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_RETENTION_H

#include "../storage/mount.h"
#include <cstdint>
#include <vector>

namespace XOS::PocketFolder {

/**
 * @brief Retain only the identifiers needed to detect stale confirmations.
 */
struct RetentionPlan {
    /**
     * @brief Previously observed workspace limit.
     */
    std::int64_t limit_ = 0;

    /**
     * @brief Existing version identifiers in catalog order.
     */
    std::vector<std::int64_t> versions_;

    /**
     * @brief Count versions that would no longer fit.
     * @param limit Proposed retention limit.
     * @return Excess version count, or zero for invalid or non-destructive input.
     */
    [[nodiscard]] std::size_t Excess(std::int64_t limit) const noexcept {
        return limit > 0 && static_cast<std::uint64_t>(limit) < versions_.size()
                   ? versions_.size() - static_cast<std::size_t>(limit)
                   : 0;
    }
};

/**
 * @brief Capture the current limit and version set without copying notes into the dialog.
 * @param space Active workspace.
 * @param plan Replaced on success.
 * @return Catalog read status.
 */
[[nodiscard]] Status InspectRetention(Workspace& space, RetentionPlan& plan);

/**
 * @brief Check the observed history again immediately before applying a new limit.
 * @param space Workspace that supplied the original confirmation.
 * @param plan Saved version identifiers and previous limit.
 * @param limit Requested positive limit.
 * @param confirmed Whether the user accepted removal for this exact value.
 * @return CONFLICT for stale or unconfirmed loss, otherwise the workspace result.
 */
[[nodiscard]] Status
ApplyRetention(Workspace& space, const RetentionPlan& plan, std::int64_t limit, bool confirmed);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_RETENTION_H
