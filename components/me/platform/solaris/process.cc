/**
 * @file process.cc
 * @brief Reads Solaris and AIX process records from the native proc filesystem.
 */

#include "../../native.h"

#include <cstdlib>
#include <cstring>
#include <fstream>

#include <sys/procfs.h>
#include <unistd.h>

namespace XOS::Me {

namespace {

/**
 * @brief Reads the psinfo record of the calling PID.
 * @return Complete native record or nullopt for inaccessible procfs.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<psinfo_t> ReadProcess() {
    /*
     * Numeric paths work on hosts without a self alias.
     */
    std::ifstream input("/proc/" + std::to_string(getpid()) + "/psinfo", std::ios::binary);
    psinfo_t      record{};
    if (!input.read(reinterpret_cast<char*>(&record), sizeof(record))) {
        return std::nullopt;
    }
    return record;
}

}  // namespace

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    /*
     * The fixed-width filename need not include a terminator when full.
     */
    const auto record = ReadProcess();
    if (!record || !record->pr_fname[0]) {
        return std::nullopt;
    }
    return std::string(record->pr_fname, strnlen(record->pr_fname, sizeof(record->pr_fname)));
}

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
#if defined(__sun)
    /*
     * The runtime owns the exec name for the lifetime of the process.
     */
    if (const auto* path = getexecname(); path && *path) {
        return std::string(path);
    }
#elif defined(_AIX)
    /*
     * AIX exposes an openable alias for the image instead of a pathname link.
     */
    const auto image = "/proc/" + std::to_string(getpid()) + "/object/a.out";
    if (access(image.c_str(), F_OK) == 0) {
        return image;
    }
#endif
    return std::nullopt;
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * psinfo records seconds and nanoseconds since the Unix epoch.
     */
    const auto record = ReadProcess();
    if (!record) {
        return std::nullopt;
    }
    const auto& start = record->pr_start;
    return std::chrono::system_clock::from_time_t(start.tv_sec) +
           std::chrono::duration_cast<std::chrono::system_clock::duration>(
               std::chrono::nanoseconds(start.tv_nsec));
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * The native record contains a flattened preview without argument boundaries.
     */
    return std::nullopt;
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
    return {};
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * The procfs ABI expresses image and resident sizes in KiB.
     */
    if (const auto record = ReadProcess()) {
        usage.resident_memory_bytes_ = static_cast<std::uint64_t>(record->pr_rssize) * 1024;
        usage.virtual_memory_bytes_  = static_cast<std::uint64_t>(record->pr_size) * 1024;
#if defined(__sun)
        usage.thread_count_ = record->pr_nlwp;
#endif
    }
}

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
    usage.descriptor_count_ = ReadDescriptorCount();
}

}  // namespace Detail

}  // namespace XOS::Me
