/**
 * @file media-preview.h
 * @brief Inline and enlarged audio/video controls using the selected workspace revision.
 */
#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_MEDIA_PREVIEW_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_MEDIA_PREVIEW_H

#include "../main/desktop.h"

namespace XOS::PocketFolder {

/** @brief Match only file categories with a playback surface. */
[[nodiscard]] inline bool IsMedia(std::string_view icon) {
    return icon == "files/film.svg" || icon == "files/audio.svg";
}

/**
 * @brief Attach a paused player to a file inspector or a modal preview.
 * @param desktop Owning session.
 * @param host Empty fixed-size group.
 * @param path Selected file.
 * @param version Zero for live data, otherwise the exact historical version.
 * @param info Metadata for the same path and version.
 * @param modal Use a larger frame and omit the expand button.
 */
void PreviewMedia(
    Desktop&               desktop,
    Group&                 host,
    const std::string&     path,
    std::int64_t           version,
    const Strata::Version& info,
    bool                   modal);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_MEDIA_PREVIEW_H
