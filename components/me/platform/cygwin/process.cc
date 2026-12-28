/**
 * @file process.cc
 * @brief Combines Cygwin image names with Windows creation and I/O counters.
 */

#include "../../native.h"

#include <windows.h>

namespace XOS::Me {

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    /*
     * Cygwin reports the executable using POSIX separators.
     */
    if (const auto path = GetExecutablePath()) {
        return path->substr(path->find_last_of('/') + 1);
    }
    return std::nullopt;
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * Windows reports creation time in 100-nanosecond units since 1601.
     */
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return std::nullopt;
    }
    constexpr std::uint64_t kEpoch = 116444736000000000ULL;
    const auto              ticks =
        (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    return std::chrono::system_clock::from_time_t(0) +
           std::chrono::nanoseconds((ticks - kEpoch) * 100);
}

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name) {
    /*
     * The host does not expose a mutable process image label.
     */
    (void)name;
    return false;
}

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    /*
     * Cygwin processes can also be assigned to Windows jobs.
     */
    Restrictions result;
    BOOL         member = FALSE;
    if (IsProcessInJob(GetCurrentProcess(), nullptr, &member)) {
        result.in_job_ = member != FALSE;
    }
    return result;
}

namespace Detail {

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
    usage.descriptor_count_ = ReadDescriptorCount();

    /*
     * Native transfer totals include non-file I/O on Windows.
     */
    IO_COUNTERS io{};
    if (GetProcessIoCounters(GetCurrentProcess(), &io)) {
        usage.read_bytes_    = io.ReadTransferCount;
        usage.written_bytes_ = io.WriteTransferCount;
    }
}

}  // namespace Detail

}  // namespace XOS::Me
