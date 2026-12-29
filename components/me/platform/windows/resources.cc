/**
 * @file resources.cc
 * @brief Reads Windows time, memory, scheduling and isolation policies.
 */

#include "../../native.h"

#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#include <psapi.h>

namespace XOS::Me {

namespace {

/**
 * @brief Combines a FILETIME without assuming alignment for a 64-bit load.
 * @param time Native timestamp borrowed for this call.
 * @return Number of 100-nanosecond ticks.
 */
[[nodiscard]] std::uint64_t Ticks(const FILETIME& time) noexcept {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

/**
 * @brief Collects creation and execution times from one native reading.
 * @param usage Caller-owned snapshot receiving user and kernel durations.
 * @return Creation time in Unix wall time, or nullopt on failure.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> ReadTimes(
    ResourceUsage& usage) noexcept {
    /*
     * Creation and exit are absolute times. Kernel and user are durations.
     */
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return std::nullopt;
    }
    usage.user_cpu_time_   = std::chrono::nanoseconds(Ticks(user) * 100);
    usage.system_cpu_time_ = std::chrono::nanoseconds(Ticks(kernel) * 100);

    /*
     * Remove the 1601 to 1970 epoch offset before scaling to nanoseconds.
     */
    constexpr std::uint64_t kEpoch  = 116444736000000000ULL;
    const auto              elapsed = std::chrono::nanoseconds((Ticks(created) - kEpoch) * 100);
    return std::chrono::system_clock::from_time_t(0) +
           std::chrono::duration_cast<std::chrono::system_clock::duration>(elapsed);
}

}  // namespace

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    ResourceUsage usage;
    return ReadTimes(usage);
}

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept {
    /*
     * Both execution counters come from the same successful system call.
     */
    ResourceUsage usage;
    if (!ReadTimes(usage)) {
        return std::nullopt;
    }
    return *usage.user_cpu_time_ + *usage.system_cpu_time_;
}

/**
 * @brief Samples the current process without including child processes.
 * @return Best-effort counters collected successively, with unsupported fields empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] ResourceUsage GetResourceUsage() {
    /*
     * Each source contributes independently. A failed lookup leaves its fields empty.
     */
    ResourceUsage result;
    (void)ReadTimes(result);
    Detail::ReadMemory(result);
    Detail::ReadCounters(result);

    /*
     * Count reserved and committed regions, excluding free address ranges.
     * Only publish a complete scan through the maximum application address.
     */
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    std::uintptr_t cursor = 0;
    std::uint64_t  total  = 0;
    while (cursor <= reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress)) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)) ||
            !region.RegionSize || cursor > UINTPTR_MAX - region.RegionSize) {
            return result;
        }
        if (region.State != MEM_FREE) {
            total += region.RegionSize;
        }
        cursor += region.RegionSize;
    }
    result.virtual_memory_bytes_ = total;
    return result;
}

/**
 * @brief Reads the native nice value or Windows priority class.
 * @return Native scheduling priority, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<int> GetPriority() noexcept {
    if (const auto priority = GetPriorityClass(GetCurrentProcess())) {
        return static_cast<int>(priority);
    }
    return std::nullopt;
}

/**
 * @brief Requests a new priority, subject to scheduler permissions.
 * @param priority Native nice value or Windows priority class.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetPriority(int priority) noexcept {
    return SetPriorityClass(GetCurrentProcess(), static_cast<DWORD>(priority));
}

/**
 * @brief Reads the process affinity mask. Linux addresses the thread group leader.
 * @return Owned CPU indices, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<CpuSet> GetCpuAffinity() {
    /*
     * A zero mask is possible when the process spans multiple processor groups.
     */
    DWORD_PTR mask   = 0;
    DWORD_PTR system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &mask, &system) || !mask) {
        return std::nullopt;
    }

    /*
     * Expand every set bit into its group-relative CPU index.
     */
    CpuSet result;
    for (unsigned cpu = 0; cpu < sizeof(mask) * 8; ++cpu) {
        if (mask & (DWORD_PTR{1} << cpu)) {
            result.push_back(cpu);
        }
    }
    return result;
}

/**
 * @brief Requests CPU affinity for the process or Linux thread group leader.
 * @param cpus Borrowed nonempty list of logical CPU indices.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetCpuAffinity(std::span<const unsigned> cpus) noexcept {
    /*
     * Reject indices outside this process's processor group before shifting.
     */
    DWORD_PTR mask = 0;
    for (const unsigned cpu : cpus) {
        if (cpu >= sizeof(mask) * 8) {
            return false;
        }
        mask |= DWORD_PTR{1} << cpu;
    }
    return mask && SetProcessAffinityMask(GetCurrentProcess(), mask);
}

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    /*
     * An enclosing job may limit either each process or the whole job.
     */
    Restrictions result;
    BOOL         member = FALSE;
    if (IsProcessInJob(GetCurrentProcess(), nullptr, &member)) {
        result.in_job_ = member != FALSE;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    if (member &&
        QueryInformationJobObject(
            nullptr, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr)) {
        const auto flags = limits.BasicLimitInformation.LimitFlags;
        if (flags & JOB_OBJECT_LIMIT_PROCESS_MEMORY) {
            result.memory_limit_bytes_ = limits.ProcessMemoryLimit;
        }
        if ((flags & JOB_OBJECT_LIMIT_JOB_MEMORY) &&
            (!result.memory_limit_bytes_ || limits.JobMemoryLimit < *result.memory_limit_bytes_)) {
            result.memory_limit_bytes_ = limits.JobMemoryLimit;
        }
    }

    /*
     * AppContainer membership is independent of job membership.
     */
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        DWORD isolated = 0;
        DWORD bytes    = 0;
        if (GetTokenInformation(token, TokenIsAppContainer, &isolated, sizeof(isolated), &bytes)) {
            result.sandboxed_ = isolated != 0;
        }
        CloseHandle(token);
    }
    return result;
}

/**
 * @brief Reads the process limits for one resource.
 * @param resource Resource and units to query.
 * @return Soft and hard bounds, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<ResourceLimit> GetResourceLimit(Resource resource) noexcept {
    /*
     * Job ceilings have no POSIX soft and hard pair.
     */
    (void)resource;
    return std::nullopt;
}

/**
 * @brief Updates only the soft bound. Serialize concurrent limit changes externally.
 * @param resource Resource whose soft bound should change.
 * @param value New bound in native resource units, nullopt for unlimited.
 * @return True on success, false for unsupported, invalid or denied requests.
 */
[[nodiscard]] bool SetSoftResourceLimit(
    Resource                     resource,
    std::optional<std::uint64_t> value) noexcept {
    (void)resource;
    (void)value;
    return false;
}

/**
 * @brief Changes the process file creation mask. Coordinate all file creation externally.
 * @param mask Permission bits to clear, in the range 0000 through 0777.
 * @return Previous mask for restoration, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<unsigned> SetFileCreationMask(unsigned mask) noexcept {
    /*
     * The Windows CRT supports only owner read and write permission bits.
     */
    if (mask & ~static_cast<unsigned>(_S_IREAD | _S_IWRITE)) {
        return std::nullopt;
    }
#if defined(_MSC_VER)
    int previous = 0;
    if (_umask_s(static_cast<int>(mask), &previous) != 0) {
        return std::nullopt;
    }
    return static_cast<unsigned>(previous);
#else
    return _umask(static_cast<int>(mask));
#endif
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * Working set bytes are resident. Pagefile usage would measure commit instead.
     */
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        usage.resident_memory_bytes_      = memory.WorkingSetSize;
        usage.peak_resident_memory_bytes_ = memory.PeakWorkingSetSize;
        usage.page_faults_                = memory.PageFaultCount;
    }
}

}  // namespace Detail

}  // namespace XOS::Me
