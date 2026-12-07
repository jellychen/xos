/**
 * @file process-info.h
 * @brief Describes one process visible to the current operating-system session.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_PROCESS_INFO_H
#define NXR_PLATFORM_BACKEND_SYSTEM_PROCESS_INFO_H

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Reports process identity and resource counters available without elevation.
 */
struct ProcessInfo {
    /**
     * @brief Native process identifier, which the system may reuse after exit.
     */
    std::uint32_t pid_ = 0;
    /**
     * @brief Parent PID reported by the kernel. Zero denotes no user-space parent.
     */
    std::optional<std::uint32_t> parent_pid_;
    /**
     * @brief Process name reported by the platform, if accessible.
     */
    std::optional<std::string> name_;
    /**
     * @brief Native absolute executable path, when the caller can read it.
     */
    std::optional<std::filesystem::path> executable_;
    /**
     * @brief Numeric operating-system user ID on platforms that expose one.
     */
    std::optional<std::uint32_t> user_id_;
    /**
     * @brief Process creation time on the system clock when available.
     */
    std::optional<std::chrono::system_clock::time_point> started_at_;
    /**
     * @brief CPU time spent in user mode over the process lifetime.
     */
    std::optional<std::chrono::nanoseconds> user_cpu_time_;
    /**
     * @brief CPU time spent in kernel mode over the process lifetime.
     */
    std::optional<std::chrono::nanoseconds> system_cpu_time_;
    /**
     * @brief Resident physical memory in bytes.
     */
    std::optional<std::uint64_t> resident_memory_bytes_;
    /**
     * @brief Number of threads reported by the operating system.
     */
    std::optional<std::uint32_t> thread_count_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_PROCESS_INFO_H
