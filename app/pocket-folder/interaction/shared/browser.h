/**
 * @file browser.h
 * @brief Share view selectors and revision timeline rows across desktop browsers.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_BROWSER_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_BROWSER_H

#include "../main/desktop.h"
#include <components/ui/view/controller/basic/combo-box.h>

namespace XOS::PocketFolder {

/**
 * @brief Match native option windows to the desktop palette and motion preference.
 * @param choice Anchored selection control.
 * @param motion Whether to animate list entrance.
 * @param width Minimum width of the option list, in logical pixels.
 */
void ChoiceStyle(UI::ComboBox& choice, bool motion, int width);

/**
 * @brief Switch workspace without carrying over a previous revision, filter or file path.
 * @param desktop Active session.
 * @param title Page heading row.
 * @param id Page-specific control identifier.
 */
void SpacePicker(Desktop& desktop, Group& title, const char* id);

/**
 * @brief Build the shared animated view switch for workspaces and directories.
 * @param desktop Active desktop.
 * @param title Parent toolbar.
 */
void BrowserModes(Desktop& desktop, Group& title);

/**
 * @brief Append one retained revision with an aligned connector, title and time.
 * @param parent Timeline content.
 * @param item Snapshot at this position.
 * @param i Zero-based index.
 * @param count Visible number of events.
 * @param baseline Whether this save is the current workspace base.
 * @return Event row ready for its caller-specific activation action.
 */
[[nodiscard]] Panel RevisionRow(
    Group&                  parent,
    const Strata::Snapshot& item,
    std::size_t             i,
    std::size_t             count,
    bool                    baseline = false);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_BROWSER_H
