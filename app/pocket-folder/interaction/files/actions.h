/**
 * @file actions.h
 * @brief Connects live file actions to native modal windows.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_ACTIONS_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_ACTIONS_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Append the create, import and folder commands to a live browser.
 * @param desktop Current desktop.
 * @param bar Directory toolbar.
 */
void AddFileActions(Desktop& desktop, Group& bar);

/**
 * @brief Bind rename and deletion to the selected live entry.
 * @param desktop Current desktop.
 * @param panel Inspector.
 * @param name Leaf name.
 * @param folder True for a directory.
 */
void EntryActions(Desktop& desktop, Group& panel, const std::string& name, bool folder);

/**
 * @brief Export a live or historical file to a fresh path.
 * @param desktop Current desktop.
 * @param path Absolute workspace path.
 * @param version Historical identifier or zero for live content.
 */
void ExportEntry(Desktop& desktop, const std::string& path, std::int64_t version);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_ACTIONS_H
