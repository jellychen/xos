/**
 * @file process.cc
 * @brief Reads Unix credentials, CPU time and process accounting.
 */

#include "../../native.h"

#include <sys/resource.h>
#include <unistd.h>

namespace XOS::Me {

namespace {

/**
 * @brief Converts a native CPU counter without losing its microsecond fraction.
 * @param time Process time borrowed for this conversion.
 * @return CPU duration in nanoseconds.
 */
[[nodiscard]] std::chrono::nanoseconds ToDuration(const timeval& time) noexcept {
    return std::chrono::seconds(time.tv_sec) + std::chrono::microseconds(time.tv_usec);
}

/**
 * @brief Copies optional Unix accounting fields present in the target libc.
 * @param native Process accounting record borrowed during this call.
 * @param result Caller-owned snapshot receiving available counters.
 */
template <typename Usage>
void ReadEvents(const Usage& native, ResourceUsage& result) noexcept {
    /*
     * Only the CPU durations are mandatory in a POSIX usage record.
     */
    if constexpr (requires {
                      native.ru_minflt;
                      native.ru_majflt;
                  }) {
        result.page_faults_ = static_cast<std::uint64_t>(native.ru_minflt) + native.ru_majflt;
    }
    if constexpr (requires {
                      native.ru_nvcsw;
                      native.ru_nivcsw;
                  }) {
        result.context_switches_ = static_cast<std::uint64_t>(native.ru_nvcsw) + native.ru_nivcsw;
    }
}

}  // namespace

/**
 * @brief Reads the current process ID.
 * @return Native process ID, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetProcessId() noexcept {
    return getpid();
}

/**
 * @brief Reads the parent ID reported by the host.
 * @return Parent ID, possibly zero, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetParentProcessId() noexcept {
    return getppid();
}

/**
 * @brief Identifies the effective user or Windows token user.
 * @return Owned decimal UID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetUserId() {
    return std::to_string(geteuid());
}

/**
 * @brief Identifies the effective group or Windows token primary group.
 * @return Owned decimal GID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetGroupId() {
    return std::to_string(getegid());
}

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept {
    /*
     * RUSAGE_SELF counts every thread without adding reaped child processes.
     */
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return std::nullopt;
    }
    return ToDuration(usage.ru_utime) + ToDuration(usage.ru_stime);
}

/**
 * @brief Samples the current process without including child processes.
 * @return Best-effort counters collected successively, with unsupported fields empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] ResourceUsage GetResourceUsage() {
    /*
     * Capture CPU, page fault and scheduling totals in one syscall.
     */
    ResourceUsage result;
    rusage        usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        result.user_cpu_time_   = ToDuration(usage.ru_utime);
        result.system_cpu_time_ = ToDuration(usage.ru_stime);
        ReadEvents(usage, result);
#if defined(__linux__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || \
    defined(__DragonFly__)
        /*
         * These kernels report peak resident memory in KiB. Zero may mean unaccounted.
         */
        if (usage.ru_maxrss > 0) {
            result.peak_resident_memory_bytes_ = static_cast<std::uint64_t>(usage.ru_maxrss) * 1024;
        }
#endif
    }

    /*
     * Other providers can succeed even when the accounting call failed.
     */
    Detail::ReadMemory(result);
    Detail::ReadCounters(result);
    return result;
}

}  // namespace XOS::Me
