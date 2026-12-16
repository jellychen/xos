/**
 * @file sliding-pane.h
 * @brief Clip a fixed-width side panel while the neighboring page reflows.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_MAIN_SLIDING_PANE_H
#define APP_POCKET_FOLDER_INTERACTION_MAIN_SLIDING_PANE_H

#include "../shared/view.h"

namespace XOS::PocketFolder {

class Desktop;

/**
 * @brief Attach a fixed-size inspector and its divider to a shared animated viewport.
 * @param desktop Session tracking the active inspector.
 * @param row Flexible content row.
 * @return Inner content panel, independent of the transition width.
 */
[[nodiscard]] Panel AddInspector(Desktop& desktop, Group& row);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_MAIN_SLIDING_PANE_H
