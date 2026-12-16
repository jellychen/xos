/**
 * @file workspace-dialog.h
 * @brief Edit workspace identity and confirm permanent deletion.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_DIALOG_H
#define APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_DIALOG_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Present a create or rename form for the selected storage disk.
 * @param desktop Current desktop.
 * @param rename True for an existing workspace.
 */
void EditWorkspace(Desktop& desktop, bool rename);

/**
 * @brief Require the exact workspace name before deleting every version.
 * @param desktop Current desktop.
 */
void DeleteWorkspace(Desktop& desktop);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_DIALOG_H
