/**
 * @file desktop-shortcut-options.h
 * @brief Describes a desktop or home screen shortcut.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_OPTIONS_H
#define NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_OPTIONS_H

#include <filesystem>
#include <string>

namespace XOS::Platform {

/**
 * @brief Selects the shortcut name and launch target.
 */
struct DesktopShortcutOptions {
    /**
     * @brief UTF-8 display name and desktop entry basename, limited to 240 UTF-8 bytes.
     * @details Use a single visible name without path separators or reserved filename characters.
     */
    std::string name_;
    /**
     * @brief Absolute path of an existing local file or directory, or empty to launch this app.
     * @details Home screen launchers support only the current application.
     */
    std::filesystem::path target_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_OPTIONS_H
