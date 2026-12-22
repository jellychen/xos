#pragma once

#include <cstdint>
#include <cstdio>
#include <optional>
#include <ctime>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace XOS::UI::Sample {

/**
 * @brief Process memory readings at one benchmark milestone.
 */
struct ResidentMemory {
    /**
     * @brief Current resident bytes, or working set on Win32.
     */
    std::optional<std::uint64_t> current_{};

    /**
     * @brief Highest resident byte count since launch, or peak working set on Win32.
     */
    std::optional<std::uint64_t> peak_{};

    /**
     * @brief Byte count charged to the process by the macOS memory ledger, if available.
     */
    std::optional<std::uint64_t> footprint_{};

    /** Private committed bytes on Windows, including pages outside the working set. */
    std::optional<std::uint64_t> private_commit_{};
};

/**
 * @brief Read native process counters outside timed scrolling and input samples.
 * @return Available current and peak counters in bytes.
 */
inline ResidentMemory ReadResidentMemory() noexcept {
    ResidentMemory result;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        result.current_ = memory.WorkingSetSize;
        result.peak_    = memory.PeakWorkingSetSize;
        result.private_commit_ = memory.PrivateUsage;
    }
#elif defined(__APPLE__)
    task_vm_info_data_t    memory{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) ==
            KERN_SUCCESS &&
        count >= TASK_VM_INFO_REV0_COUNT) {
        result.current_ = memory.resident_size;
        result.peak_    = memory.resident_size_peak;
        if (count >= TASK_VM_INFO_REV1_COUNT) {
            result.footprint_ = memory.phys_footprint;
        }
    }
#else
    rusage memory{};
    if (getrusage(RUSAGE_SELF, &memory) == 0 && memory.ru_maxrss >= 0) {
        result.peak_ = static_cast<std::uint64_t>(memory.ru_maxrss) * 1024;
    }
#if defined(__linux__)
    if (auto* statm = std::fopen("/proc/self/statm", "r")) {
        const auto         pageSize = sysconf(_SC_PAGESIZE);
        unsigned long long pages{};
        if (pageSize > 0 && std::fscanf(statm, "%*s %llu", &pages) == 1) {
            result.current_ = static_cast<std::uint64_t>(pages) * pageSize;
        }
        std::fclose(statm);
    }
#endif
#endif
    return result;
}

/** Process CPU time across threads. Windows std::clock measures elapsed wall time. */
inline double ProcessSeconds() noexcept {
#if defined(_WIN32)
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) return -1;
    const auto ticks = [](FILETIME value) {
        return (std::uint64_t(value.dwHighDateTime) << 32) + value.dwLowDateTime;
    };
    return static_cast<double>(ticks(kernel) + ticks(user)) / 1e7;
#else
    const auto elapsed = std::clock();
    return elapsed == std::clock_t(-1) ? -1. : double(elapsed) / CLOCKS_PER_SEC;
#endif
}

}
