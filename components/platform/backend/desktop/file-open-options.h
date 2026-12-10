/**
 * @file file-open-options.h
 * @brief Selects a system handler for one local file open request.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_FILE_OPEN_OPTIONS_H
#define NXR_PLATFORM_BACKEND_DESKTOP_FILE_OPEN_OPTIONS_H

#include <string>

namespace XOS::Platform {

/**
 * @brief Selects how the operating system chooses an application to open a file.
 */
enum class FileOpenMode {
    /**
     * @brief Use the system's current file association.
     */
    DEFAULT_APPLICATION,
    /**
     * @brief Open the file in the registered application identified by the caller.
     */
    SPECIFIC_APPLICATION,
    /**
     * @brief Let the user choose an application through the system's Open With interface.
     */
    CHOOSE_APPLICATION,
};

/**
 * @brief Controls the application choice for an individual file open request.
 */
struct FileOpenOptions {
    /**
     * @brief Handler selection strategy for this request.
     */
    FileOpenMode mode_ = FileOpenMode::DEFAULT_APPLICATION;
    /**
     * @brief Registered Windows ProgID or executable name, macOS bundle ID, Linux .desktop ID,
     * or Android package name.
     * @details Required in SPECIFIC_APPLICATION mode and empty otherwise. The identifier may
     * contain up to 255 ASCII letters, digits, dots, underscores and hyphens, beginning with a
     * letter or digit. For example, com.apple.TextEdit or org.gnome.TextEditor.desktop.
     */
    std::string application_id_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_FILE_OPEN_OPTIONS_H
