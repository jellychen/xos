/**
 * @file order.h
 * @brief Orders rows without moving workspace identities.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_WORKSPACES_ORDER_H
#define APP_POCKET_FOLDER_INTERACTION_WORKSPACES_ORDER_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Borrow one row from the catalog for a single layout pass.
 */
struct WorkspaceItem {
    /**
     * @brief Index in the unsorted list.
     */
    std::size_t index_;

    /**
     * @brief Display metadata borrowed from the disk cache until the next mutation.
     */
    const Summary* summary_;
};

/**
 * @brief Keep catalog cells aligned with their sortable headers at all window sizes.
 * @param cell Header or data cell in a horizontal row.
 * @param column Column determining the shared width and localized minimum.
 */
void SizeWorkspaceCell(UI::Element& cell, WorkspaceOrder column);

/**
 * @brief Create sortable header controls.
 * @param desktop Session owning the order.
 * @param headings Header row.
 */
void OrderControls(Desktop& desktop, Group& headings);

/**
 * @brief Retrieve summaries once per row before comparing values.
 * @param desktop Session with the current catalog.
 * @return Ordered catalog indices and optional metadata.
 */
[[nodiscard]] std::vector<WorkspaceItem> OrderedItems(Desktop& desktop);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_WORKSPACES_ORDER_H
