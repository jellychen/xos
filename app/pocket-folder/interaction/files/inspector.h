/**
 * @file inspector.h
 * @brief Bind live or saved file details to the current browser selection.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_INSPECTOR_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_INSPECTOR_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Replace the file inspector without rebuilding the directory.
 * @param desktop Active desktop.
 * @param slot Inspector host.
 * @param index Absolute directory index before filtering.
 */
void InspectFile(Desktop& desktop, Group& slot, std::size_t index);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_INSPECTOR_H
