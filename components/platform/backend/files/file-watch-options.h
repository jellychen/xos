/**
 * @file file-watch-options.h
 * @brief Controls filesystem watch scope and fallback sampling.
 */

#ifndef NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_OPTIONS_H
#define NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_OPTIONS_H

#include <chrono>

namespace XOS::Platform {

/**
 * @brief Configures a file or directory watch.
 */
struct FileWatchOptions {
    /**
     * @brief Includes descendants when the watched path is a directory.
     * @details Directory symlinks are not traversed.
     */
    bool recursive_ = false;
    /**
     * @brief Delay between periodic scans when no native notification requests an earlier scan.
     */
    std::chrono::milliseconds interval_ = std::chrono::milliseconds(250);
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_OPTIONS_H
