/**
 * @file pages.h
 * @brief Declares feature entry points for the desktop shell.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_MAIN_PAGES_H
#define APP_POCKET_FOLDER_INTERACTION_MAIN_PAGES_H

#include "desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Build the navigation, disk selector and page chrome.
 * @param desktop Current desktop.
 * @param root Vertical frame root.
 */
void Shell(Desktop& desktop, Group& root);

/**
 * @brief Allow switching or opening disks even when the sidebar is hidden.
 * @param desktop Current desktop.
 * @param bar Host row.
 * @param inspection Render a disk picker that stays on the inspection page.
 */
void DiskSelector(Desktop& desktop, Group& bar, bool inspection = false);

/**
 * @brief Build workspace selection and details.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Workspaces(Desktop& desktop, Group& body);

/**
 * @brief Build workspace history.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void History(Desktop& desktop, Group& body);

/**
 * @brief Describe the net change count for the current working tree.
 * @param count Number of changed paths, negative if no baseline exists.
 * @return Localized draft subtitle.
 */
[[nodiscard]] std::string DraftSubtitle(std::int64_t count);

/**
 * @brief Explain version navigation and the scope of recovery.
 * @param desktop Active session.
 */
void HistoryHelp(Desktop& desktop);

/**
 * @brief Show the live or historical directory.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Files(Desktop& desktop, Group& body);

/**
 * @brief Present mount controls.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Mounts(Desktop& desktop, Group& body);

/**
 * @brief Explain desktop folder access.
 * @param desktop Current desktop.
 */
void MountHelp(Desktop& desktop);

/**
 * @brief Explain disks, workspace history and safe access from other apps.
 * @param desktop Current desktop.
 */
void StorageGuide(Desktop& desktop);

/**
 * @brief Present offline inspection and recovery.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Doctor(Desktop& desktop, Group& body);

/**
 * @brief Present appearance and storage options.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Settings(Desktop& desktop, Group& body);

/**
 * @brief Show buyout pricing and activation state.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Plans(Desktop& desktop, Group& body);

/**
 * @brief Show the new disk form or existing file picker.
 * @param desktop Current desktop.
 * @param create True to create.
 */
void DiskDialog(Desktop& desktop, bool create);

/**
 * @brief Collect a single log for one workspace or all changed workspaces on this disk.
 * @param desktop Current desktop.
 * @param all Include changed workspaces outside the current search results.
 */
void VersionDialog(Desktop& desktop, bool all = false);

/**
 * @brief Offer a new workspace at a chosen location or an existing storage file.
 * @param desktop Empty desktop.
 * @param root Client area.
 */
void FirstFolder(Desktop& desktop, Group& root);

/**
 * @brief Open a workspace in the file manager, connecting it if necessary.
 * @param desktop Desktop containing the selected storage file.
 * @param name Workspace to reveal.
 */
void OpenFolder(Desktop& desktop, const std::string& name);

/**
 * @brief Obtain the command name for the host file manager.
 * @return Localized control text.
 */
[[nodiscard]] std::string FolderCommand();

/**
 * @brief Disconnect the current volume, optionally asking for confirmation.
 * @param desktop Current desktop.
 */
void DisconnectDisk(Desktop& desktop);

/**
 * @brief Show the selected folder.
 * @param desktop Current desktop.
 * @param version Immutable view or zero for live content.
 * @param folder Absolute workspace path.
 * @param label Optional saved title when entering from the history page.
 */
void Browse(
    Desktop&         desktop,
    std::int64_t     version,
    std::string      folder,
    std::string_view label = {});

/**
 * @brief Build a consistent page title and action row.
 * @param body Interior pane.
 * @param title Localized title.
 * @return Action container.
 */
[[nodiscard]] Panel Heading(Group& body, const std::string& title);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_MAIN_PAGES_H
