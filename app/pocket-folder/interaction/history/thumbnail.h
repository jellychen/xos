/**
 * @file thumbnail.h
 * @brief Decode historical photographs without exporting files to the host.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_HISTORY_THUMBNAIL_H
#define APP_POCKET_FOLDER_INTERACTION_HISTORY_THUMBNAIL_H

#include "../main/desktop.h"

namespace XOS::PocketFolder::Detail {

/**
 * @brief Attach an optional snapshot image to the newly selected inspector.
 * @param desktop Active session owning the UI event loop.
 * @param box Preview frame with a folder fallback and a read-only browse action.
 * @param icon Matching file icon in the change list.
 * @param version Immutable revision to read. The live path is never consulted.
 * @param path Absolute file name in the snapshot.
 */
void ShowThumbnail(
    Desktop&           desktop,
    Group&             box,
    Group&             icon,
    std::int64_t       version,
    const std::string& path);

}  // namespace XOS::PocketFolder::Detail

#endif  // APP_POCKET_FOLDER_INTERACTION_HISTORY_THUMBNAIL_H
