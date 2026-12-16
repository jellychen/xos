/**
 * @file file-icon.h
 * @brief Maps display names to portable vector artwork.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ICON_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ICON_H

#include <string>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Select a file icon without probing or loading the file.
 * @param path Workspace-relative or absolute name.
 * @param missing True when a historical path is absent from the current workspace.
 * @return Asset relative to the resources directory.
 */
[[nodiscard]] std::string_view FileIcon(std::string_view path, bool missing = false);

/**
 * @brief Match localized file kinds to the same artwork as the list and inspector.
 * @param art Bundled icon path.
 * @return Localized display name, including the fallback for unknown types.
 */
[[nodiscard]] std::string FileKind(std::string_view art);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ICON_H
