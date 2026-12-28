/**
 * @file resource-usage.h
 * @brief Holds independent process counters. Missing values are unavailable.
 */

#ifndef XOS_ME_RESOURCE_USAGE_H
#define XOS_ME_RESOURCE_USAGE_H

#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::Me {

/**
 * @brief Holds independent process counters. Missing values are unavailable.
 */
struct ResourceUsage {
    /**
     * @brief CPU time spent executing user code across all threads.
     */
    std::optional<std::chrono::nanoseconds> user_cpu_time_;

    /**
     * @brief CPU time charged to kernel work across all threads.
     */
    std::optional<std::chrono::nanoseconds> system_cpu_time_;

    /**
     * @brief Current resident memory or working set in bytes.
     */
    std::optional<std::uint64_t> resident_memory_bytes_;

    /**
     * @brief Largest reported resident set in bytes.
     */
    std::optional<std::uint64_t> peak_resident_memory_bytes_;

    /**
     * @brief Current virtual address space in bytes.
     */
    std::optional<std::uint64_t> virtual_memory_bytes_;

    /**
     * @brief Allocated WebAssembly linear memory capacity in bytes.
     */
    std::optional<std::uint64_t> linear_memory_bytes_;

    /**
     * @brief Number of live threads.
     */
    std::optional<std::uint64_t> thread_count_;

    /**
     * @brief Open file descriptors on Unix or kernel handles on Windows.
     */
    std::optional<std::uint64_t> descriptor_count_;

    /**
     * @brief Storage bytes read, or transferred input bytes on Windows.
     */
    std::optional<std::uint64_t> read_bytes_;

    /**
     * @brief Storage bytes written, or transferred output bytes on Windows.
     */
    std::optional<std::uint64_t> written_bytes_;

    /**
     * @brief Total minor and major page faults.
     */
    std::optional<std::uint64_t> page_faults_;

    /**
     * @brief Voluntary and involuntary context switches combined.
     */
    std::optional<std::uint64_t> context_switches_;
};

}  // namespace XOS::Me

#endif  // XOS_ME_RESOURCE_USAGE_H
