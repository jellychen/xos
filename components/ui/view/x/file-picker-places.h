/**
 * @file file-picker-places.h
 * @brief Share bookmarks and recent directories across file picker sessions.
 */

#ifndef XOS_UI_VIEW_X_FILE_PICKER_PLACES_H
#define XOS_UI_VIEW_X_FILE_PICKER_PLACES_H

#include <filesystem>
#include <vector>

namespace XOS::UI {

/**
 * @brief Locations shared between openings by the caller on the UI thread.
 */
struct FilePickerPlaces {
    /**
     * @brief User-pinned directories.
     */
    std::vector<std::filesystem::path> bookmarks_;

    /**
     * @brief Recently confirmed directories, newest first.
     */
    std::vector<std::filesystem::path> recent_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_X_FILE_PICKER_PLACES_H
