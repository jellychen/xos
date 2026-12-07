/**
 * @file backend-options.h
 * @brief Configures application identity and startup registration.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_OPTIONS_H
#define NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_OPTIONS_H

#include <filesystem>
#include <string>

namespace XOS::Platform {

/**
 * @brief Configures application identity and startup registration.
 */
struct BackendOptions {
    /**
     * @brief Application directory component and desktop login registration identifier.
     */
    std::string application_id_;
    /**
     * @brief Windows or Linux login executable. An empty path selects the current executable.
     */
    std::filesystem::path startup_executable_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_OPTIONS_H
