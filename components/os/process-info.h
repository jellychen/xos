/**
 * @file process-info.h
 * @brief Represents a visible process and the resource counters its OS exposes.
 */

#ifndef NXR_OS_PROCESS_INFO_H
#define NXR_OS_PROCESS_INFO_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace XOS::OS {

/**
 * @brief A process snapshot. Absent fields are unavailable or omitted from the inventory.
 */
struct ProcessInfo {
    /**
     * @brief Process and parent IDs in the current PID namespace.
     */
    std::int64_t                pid_ = 0;
    std::optional<std::int64_t> parent_pid_;

    /**
     * @brief Native process name, executable path, and state when readable.
     */
    std::optional<std::string> name_;
    std::optional<std::string> executable_;
    std::optional<std::string> state_;

    /**
     * @brief Real user/group IDs and process creation wall time.
     */
    std::optional<std::uint64_t>                         user_id_;
    std::optional<std::uint64_t>                         group_id_;
    std::optional<std::chrono::system_clock::time_point> started_at_;

    /**
     * @brief Cumulative user and kernel CPU time and current thread and descriptor counts.
     *        On Windows, handle_count_ counts OS handles.
     */
    std::optional<std::chrono::nanoseconds> user_cpu_time_;
    std::optional<std::chrono::nanoseconds> system_cpu_time_;
    std::optional<std::uint64_t>            thread_count_;
    std::optional<std::uint64_t>            descriptor_count_;
    std::optional<std::uint64_t>            handle_count_;

    /**
     * @brief Current/peak resident RAM and mapped or reserved virtual address space in bytes.
     */
    std::optional<std::uint64_t> resident_memory_bytes_;
    std::optional<std::uint64_t> peak_resident_memory_bytes_;
    std::optional<std::uint64_t> virtual_memory_bytes_;
    std::optional<std::uint64_t> peak_virtual_memory_bytes_;

    /**
     * @brief Private committed, shared resident, swapped, and OS-accounted footprint bytes.
     *        Linux shared bytes count resident shared-memory mappings. Windows private bytes
     *        count committed pages.
     */
    std::optional<std::uint64_t> private_memory_bytes_;
    std::optional<std::uint64_t> shared_memory_bytes_;
    std::optional<std::uint64_t> swap_bytes_;
    std::optional<std::uint64_t> physical_footprint_bytes_;
    std::optional<std::uint64_t> peak_physical_footprint_bytes_;

    /**
     * @brief Total, minor and major page faults since process start.
     */
    std::optional<std::uint64_t> page_faults_;
    std::optional<std::uint64_t> minor_page_faults_;
    std::optional<std::uint64_t> major_page_faults_;

    /**
     * @brief Cumulative native read/write bytes and operation counts.
     *        Windows accounts general I/O transfers. Linux and macOS report storage bytes.
     */
    std::optional<std::uint64_t> read_bytes_;
    std::optional<std::uint64_t> written_bytes_;
    std::optional<std::uint64_t> read_operations_;
    std::optional<std::uint64_t> write_operations_;

    /**
     * @brief Cumulative voluntary and involuntary context switches when reported.
     */
    std::optional<std::uint64_t> voluntary_context_switches_;
    std::optional<std::uint64_t> involuntary_context_switches_;
};

}  // namespace XOS::OS

#endif  // NXR_OS_PROCESS_INFO_H
