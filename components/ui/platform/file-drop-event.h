/**
 * @file file-drop-event.h
 * @brief Carries files dropped by the desktop into an opted-in component.
 */

#ifndef NXR_UI_PLATFORM_FILE_DROP_EVENT_H
#define NXR_UI_PLATFORM_FILE_DROP_EVENT_H

#include "include/core/SkPoint.h"

#include <filesystem>
#include <vector>

namespace XOS::UI {

/**
 * @brief Ordered local paths delivered by a completed file drop on the UI thread.
 */
struct FileDropEvent {
    /**
     * @brief Drop position in window client coordinates, in logical pixels.
     */
    SkPoint position_ = SkPoint::Make(0, 0);

    /**
     * @brief Files and directories in native order, including each platform's path encoding.
     */
    std::vector<std::filesystem::path> paths_;
};

}

#endif
