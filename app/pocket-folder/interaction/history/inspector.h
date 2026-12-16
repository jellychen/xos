/**
 * @file inspector.h
 * @brief Selected version details and whole-workspace recovery.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_HISTORY_INSPECTOR_H
#define APP_POCKET_FOLDER_INTERACTION_HISTORY_INSPECTOR_H

#include "../main/desktop.h"

namespace XOS::PocketFolder::Detail {

// Historical deletions are informational. Keep warning red for destructive actions.
inline constexpr SkColor kRemoved = 0xffd2afff;

/**
 * @brief Present searchable changes between two immutable snapshots.
 * @param desktop Active session.
 * @param from Baseline snapshot.
 * @param to Selected snapshot.
 */
void Changes(Desktop& desktop, std::int64_t from, std::int64_t to);

/**
 * @brief Replace only the inspector and preserve the current scroll position.
 * @param desktop Active session.
 * @param slot Fixed right rail.
 * @param item Selected saved version.
 * @param previous Next older retained version before filtering or zero for the earliest.
 */
void InspectVersion(
    Desktop&                desktop,
    Group&                  slot,
    const Strata::Snapshot& item,
    std::int64_t            previous);

/**
 * @brief Display a guarded confirmation or explain the action blocking recovery.
 * @param desktop Active session.
 * @param version Target snapshot identifier.
 * @param name Display label for the selected version.
 */
void ConfirmRestore(Desktop& desktop, std::int64_t version, const std::string& name);

}  // namespace XOS::PocketFolder::Detail

#endif  // APP_POCKET_FOLDER_INTERACTION_HISTORY_INSPECTOR_H
