/**
 * @file preview.h
 * @brief Render bounded previews for the file inspector and native modal.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_PREVIEW_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_PREVIEW_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Start a bounded photo decode for a recycled row or selected file.
 * @param desktop Active desktop.
 * @param slot Unique owner of this binding, replaced on recycle.
 * @param path Absolute file name at the chosen version.
 * @param version Zero for live or a retained snapshot.
 * @param caption Optional metadata line to receive source dimensions.
 */
void FileArtwork(
    Desktop&           desktop,
    const Panel&       slot,
    const std::string& path,
    std::int64_t       version,
    const Label&       caption = {});

/**
 * @brief Open a read-only file preview with a native export action.
 * @param desktop Active desktop.
 * @param path Absolute live or historical file name.
 * @param version Zero for live or a retained snapshot.
 */
void PreviewFile(Desktop& desktop, const std::string& path, std::int64_t version);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_PREVIEW_H
