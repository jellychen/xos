/**
 * @file proc-memory.h
 * @brief Reads memory information from Linux-compatible procfs and POSIX page sizing.
 */

#ifndef NXR_PLATFORM_BACKEND_PROC_MEMORY_H
#define NXR_PLATFORM_BACKEND_PROC_MEMORY_H

#include "backend-internal.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <sstream>

#include <unistd.h>

namespace XOS::Platform::Internal {

/**
 * @brief Reads a procfs memory quantity expressed in KiB.
 * @param fields Stream positioned before the quantity and unit.
 * @return Bytes, or no value for a malformed value or a conversion overflow.
 */
inline std::optional<std::uint64_t> ReadMemoryBytes(std::istream& fields) {
    std::string text, unit;
    if (!(fields >> text >> unit) || unit != "kB") {
        return std::nullopt;
    }
    std::uint64_t kib    = 0;
    const auto    end    = text.data() + text.size();
    const auto    parsed = std::from_chars(text.data(), end, kib);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        kib > std::numeric_limits<std::uint64_t>::max() / 1024) {
        return std::nullopt;
    }
    return kib * 1024;
}

/**
 * @brief Reads the system memory counters supplied by procfs.
 * @param file Stream positioned at the beginning of the memory report.
 * @return Memory snapshot or an error when the required total is missing or malformed.
 */
inline Result<MemoryInfo> ParseProcMemory(std::istream& file) {
    using Counter = std::pair<std::string_view, std::optional<std::uint64_t> MemoryInfo::*>;
    constexpr std::array<Counter, 10> kCounters{
        {
         {"MemAvailable:", &MemoryInfo::available_bytes_},
         {"MemFree:", &MemoryInfo::free_bytes_},
         {"Cached:", &MemoryInfo::cached_bytes_},
         {"Buffers:", &MemoryInfo::buffers_bytes_},
         {"Active:", &MemoryInfo::active_bytes_},
         {"Inactive:", &MemoryInfo::inactive_bytes_},
         {"SwapTotal:", &MemoryInfo::swap_total_bytes_},
         {"SwapFree:", &MemoryInfo::swap_free_bytes_},
         {"Committed_AS:", &MemoryInfo::committed_bytes_},
         {"CommitLimit:", &MemoryInfo::commit_limit_bytes_},
         }
    };
    MemoryInfo info{};
    for (std::string line; std::getline(file, line);) {
        std::istringstream fields(std::move(line));
        std::string        key;
        fields >> key;
        if (key == "MemTotal:") {
            const auto total = ReadMemoryBytes(fields);
            if (!total) {
                return Error{ErrorCode::SYSTEM_ERROR, "Invalid procfs physical memory total"};
            }
            info.total_bytes_ = *total;
        } else {
            const auto counter =
                std::find_if(kCounters.begin(), kCounters.end(), [&](const Counter& entry) {
                    return entry.first == key;
                });
            if (counter != kCounters.end()) {
                info.*counter->second = ReadMemoryBytes(fields);
            }
        }
    }
    if (info.total_bytes_ == 0) {
        return Unavailable("Physical memory data is unavailable");
    }
    if (info.available_bytes_ && *info.available_bytes_ <= info.total_bytes_) {
        info.used_bytes_ = info.total_bytes_ - *info.available_bytes_;
    }
    return info;
}

/**
 * @brief Reads Linux-compatible counters and records the native memory page size.
 * @return Memory snapshot, or an error when procfs cannot supply physical capacity.
 */
inline Result<MemoryInfo> ProcMemoryInfo() {
    std::ifstream file("/proc/meminfo");
    auto          result = ParseProcMemory(file);
    if (auto* info = std::get_if<MemoryInfo>(&result)) {
        const auto pageSize = sysconf(_SC_PAGESIZE);
        if (pageSize > 0) {
            info->page_size_bytes_ = static_cast<std::uint64_t>(pageSize);
        }
    }
    return result;
}

/**
 * @brief Reads physical capacity when a sandbox limits procfs access.
 * @param failure Error retained when sizing through sysconf also fails.
 * @return Capacity and page size or the original provider error.
 */
inline Result<MemoryInfo> PosixMemoryCapacity(Error failure) {
    const auto pages    = sysconf(_SC_PHYS_PAGES);
    const auto pageSize = sysconf(_SC_PAGESIZE);
    if (pages <= 0 || pageSize <= 0) {
        return failure;
    }
    const auto count = static_cast<std::uint64_t>(pages);
    const auto bytes = static_cast<std::uint64_t>(pageSize);
    if (count > std::numeric_limits<std::uint64_t>::max() / bytes) {
        return Error{ErrorCode::SYSTEM_ERROR, "Physical memory size exceeds the supported range"};
    }
    return MemoryInfo{.total_bytes_ = count * bytes, .page_size_bytes_ = bytes};
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_PROC_MEMORY_H
