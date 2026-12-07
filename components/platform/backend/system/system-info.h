/**
 * @file system-info.h
 * @brief Describes the operating system, CPU, and uptime.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_SYSTEM_INFO_H
#define NXR_PLATFORM_BACKEND_SYSTEM_SYSTEM_INFO_H

#include <chrono>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Describes the operating system, CPU, and uptime.
 */
struct SystemInfo {
    /**
     * @brief Operating system family name.
     */
    std::string name_;
    /**
     * @brief Version reported by the operating system.
     */
    std::string version_;
    /**
     * @brief Machine architecture reported by the native backend.
     */
    std::string architecture_;
    /**
     * @brief CPU model or brand, when available.
     */
    std::optional<std::string> cpu_model_;
    /**
     * @brief Logical processor count, or zero if unknown.
     */
    unsigned int logical_cpu_count_ = 0;
    /**
     * @brief Elapsed time since boot, in seconds, when available.
     */
    std::optional<std::chrono::seconds> uptime_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_SYSTEM_INFO_H
