/**
 * @file desktop-shortcut-result.h
 * @brief Reports the outcome of a desktop shortcut request.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_RESULT_H
#define NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_RESULT_H

#include <filesystem>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Describes how far desktop shortcut creation has progressed.
 */
enum class DesktopShortcutState {
    /**
     * @brief The shortcut file exists at the returned location.
     */
    CREATED,
    /**
     * @brief The host accepted the request and the system controls confirmation and placement.
     */
    REQUESTED,
};

/**
 * @brief Reports a created desktop file or a pending home screen request.
 */
struct DesktopShortcutResult {
    /**
     * @brief Whether the shortcut was written or a launcher request was submitted.
     */
    DesktopShortcutState state_;
    /**
     * @brief Absolute shortcut location for file-based desktop implementations.
     */
    std::optional<std::filesystem::path> path_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_RESULT_H
