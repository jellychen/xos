/**
 * @file file-picker-filter.h
 * @brief Select a named set of file extensions for the picker.
 */

#ifndef XOS_UI_VIEW_X_FILE_PICKER_FILTER_H
#define XOS_UI_VIEW_X_FILE_PICKER_FILTER_H

#include <string>
#include <vector>

namespace XOS::UI {

/**
 * @brief A named extension filter. An empty extension list accepts all files.
 */
struct FilePickerFilter {
    /**
     * @brief Caption displayed in the filter menu.
     */
    std::string label_;

    /**
     * @brief Case-insensitive suffixes such as "blend", ".blend" or "*.blend".
     */
    std::vector<std::string> extensions_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_X_FILE_PICKER_FILTER_H
