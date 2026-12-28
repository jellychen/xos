/**
 * @file file-picker-options.h
 * @brief Configures a callable file picker and its reusable locations.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_OPTIONS_H
#define NXR_UI_VIEW_X_FILE_PICKER_OPTIONS_H

#include "backend/window-options.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace XOS::UI {

/** @brief Controls which paths the dialog may return. */
enum class FilePickerMode {
    OPEN_FILE,
    OPEN_FILES,
    OPEN_DIRECTORY,
    SAVE_FILE,
};

/** @brief A named extension filter. An empty extension list accepts all files. */
struct FilePickerFilter {
    /** @brief Caption displayed in the filter menu. */
    std::string label_;

    /** @brief Case-insensitive suffixes such as "blend", ".blend" or "*.blend". */
    std::vector<std::string> extensions_;
};

/** @brief Locations shared between openings by the caller on the UI thread. */
struct FilePickerPlaces {
    /** @brief User-pinned directories. */
    std::vector<std::filesystem::path> bookmarks_;

    /** @brief Recently confirmed directories, newest first. */
    std::vector<std::filesystem::path> recent_;
};

/** @brief Settings for an owner-modal file picker. */
struct FilePickerOptions {
    /** @brief Native size, rendering mode and required modal owner. */
    WindowOptions window_{
        .width_                  = 960,
        .height_                 = 560,
        .min_width_              = 790,
        .min_height_             = 416,
        .titlebar_button_center_ = 26,
        .custom_title_bar_       = true};

    /** @brief File, multi-file, folder or save-path selection. */
    FilePickerMode mode_ = FilePickerMode::OPEN_FILE;

    /** @brief Initial folder, or the working directory when empty. */
    std::filesystem::path directory_;

    /** @brief Initial filename shown in the footer. */
    std::filesystem::path filename_;

    /** @brief Optional filter menu. The first entry is initially selected. */
    std::vector<FilePickerFilter> filters_;

    /** @brief Shared locations, or private state for this opening when empty. */
    std::shared_ptr<FilePickerPlaces> places_;

    /** @brief Include hidden entries on startup. */
    bool show_hidden_ = false;

    /** @brief English or Simplified Chinese. Empty uses the application language, then English. */
    std::string locale_;

    /** @brief Allowed suffixes across all filters, such as "jpg", ".PNG" or "*.tar.gz". */
    std::vector<std::string> extensions_;

    /** @brief Override the content palette. Empty follows the native window appearance. */
    std::optional<bool> dark_;
};

}

#endif
