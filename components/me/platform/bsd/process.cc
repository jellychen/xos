/**
 * @file process.cc
 * @brief Reads native BSD sysctl records for the calling process.
 */

#include "../../native.h"

#include <cstdlib>
#include <cstring>
#include <string_view>

#include <sys/param.h>
#include <sys/sysctl.h>
#include <unistd.h>

#if defined(__FreeBSD__)
#include <sys/cpuset.h>
#include <sys/user.h>
#elif defined(__DragonFly__)
#include <sys/kinfo.h>
#endif

namespace XOS::Me {

namespace {

#if defined(__NetBSD__)
/**
 * @brief Selects the extended process record used by KERN_PROC2.
 */
using Record = kinfo_proc2;
#else
/**
 * @brief Selects the native process record returned for a single PID.
 */
using Record = kinfo_proc;
#endif

/**
 * @brief Reads one complete process record using the target kernel layout.
 * @return Native data or nullopt on denial or a layout mismatch.
 */
[[nodiscard]] std::optional<Record> ReadRecord() noexcept {
    /*
     * NetBSD and OpenBSD require the record size and requested count.
     */
#if defined(__NetBSD__)
    int selector[] = {CTL_KERN, KERN_PROC2, KERN_PROC_PID, getpid(), sizeof(Record), 1};
#elif defined(__OpenBSD__)
    int selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid(), sizeof(Record), 1};
#else
    int selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
#endif
    Record      record{};
    std::size_t bytes = sizeof(record);
    if (sysctl(selector, std::size(selector), &record, &bytes, nullptr, 0) != 0 ||
        bytes != sizeof(record)) {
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
     * The C runtime owns the program label. Return an independent copy.
     */
    if (const char* name = getprogname(); name && *name) {
        return std::string(name);
    }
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
     * setproctitle changes the displayed argument list, not the executable name.
     */
    (void)name;
    return false;
}

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
#ifdef KERN_PROC_PATHNAME
    /*
     * NetBSD places the pathname selector after the PID.
     */
#if defined(__NetBSD__)
    int selector[] = {CTL_KERN, KERN_PROC_ARGS, getpid(), KERN_PROC_PATHNAME};
#else
    int selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, getpid()};
#endif
    char        path[MAXPATHLEN]{};
    std::size_t size = sizeof(path);
    if (sysctl(selector, 4, path, &size, nullptr, 0) == 0 && size && path[0] &&
        std::memchr(path, 0, sizeof(path))) {
        return std::string(path);
    }
#endif
    return std::nullopt;
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * Query the required size first. The returned bytes contain NUL-delimited
     * strings, prefixed by an argv pointer table on OpenBSD.
     */
#if defined(__OpenBSD__) || defined(__NetBSD__)
    int selector[] = {CTL_KERN, KERN_PROC_ARGS, getpid(), KERN_PROC_ARGV};
#else
    int selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_ARGS, getpid()};
#endif
    std::size_t size = 0;
    if (sysctl(selector, 4, nullptr, &size, nullptr, 0) != 0 || !size) {
        return std::nullopt;
    }
    std::string bytes(size, '\0');
    if (sysctl(selector, 4, bytes.data(), &size, nullptr, 0) != 0 || !size || size > bytes.size()) {
        return std::nullopt;
    }
    bytes.resize(size);

    /*
     * Skip the pointer table without dereferencing kernel-provided addresses.
     */
    std::size_t offset = 0;
#if defined(__OpenBSD__)
    while (size - offset >= sizeof(char*)) {
        char* pointer = nullptr;
        std::memcpy(&pointer, bytes.data() + offset, sizeof(pointer));
        offset += sizeof(pointer);
        if (!pointer) {
            break;
        }
    }
#endif

    /*
     * Preserve empty arguments and reject a truncated final string.
     */
    Arguments result;
    while (offset < size) {
        const auto end = bytes.find('\0', offset);
        if (end == bytes.npos) {
            return std::nullopt;
        }
        result.emplace_back(bytes, offset, end - offset);
        offset = end + 1;
    }
    return result;
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * A missing process record cannot establish a wall-clock origin.
     */
    const auto record = ReadRecord();
    if (!record) {
        return std::nullopt;
    }
#if defined(__FreeBSD__)
    const auto& start = record->ki_start;
    return std::chrono::system_clock::from_time_t(start.tv_sec) +
           std::chrono::microseconds(start.tv_usec);
#elif defined(__DragonFly__)
    const auto& start = record->kp_start;
    return std::chrono::system_clock::from_time_t(start.tv_sec) +
           std::chrono::microseconds(start.tv_usec);
#elif defined(__NetBSD__) || defined(__OpenBSD__)
    if (record->p_ustart_sec) {
        return std::chrono::system_clock::from_time_t(record->p_ustart_sec) +
               std::chrono::microseconds(record->p_ustart_usec);
    }
#endif
    return std::nullopt;
}

/**
 * @brief Reads the process affinity mask. Linux addresses the thread group leader.
 * @return Owned CPU indices, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<CpuSet> GetCpuAffinity() {
#if defined(__FreeBSD__)
    /*
     * Query the current process rather than just the polling thread.
     */
    cpuset_t mask{};
    if (cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, sizeof(mask), &mask) == 0) {
        CpuSet cpus;
        for (unsigned cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            if (CPU_ISSET(cpu, &mask)) {
                cpus.push_back(cpu);
            }
        }
        return cpus;
    }
#endif
    return std::nullopt;
}

/**
 * @brief Requests CPU affinity for the process or Linux thread group leader.
 * @param cpus Borrowed nonempty list of logical CPU indices.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetCpuAffinity(std::span<const unsigned> cpus) noexcept {
#if defined(__FreeBSD__)
    /*
     * Only submit a complete representable CPU set.
     */
    cpuset_t mask{};
    for (const auto cpu : cpus) {
        if (cpu >= CPU_SETSIZE) {
            return false;
        }
        CPU_SET(cpu, &mask);
    }
    return !cpus.empty() &&
           cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, sizeof(mask), &mask) == 0;
#else
    (void)cpus;
    return false;
#endif
}

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    /*
     * FreeBSD exposes jail membership through a read-only process sysctl.
     */
    Restrictions result;
#if defined(__FreeBSD__)
    int         jailed = 0;
    std::size_t bytes  = sizeof(jailed);
    if (sysctlbyname("security.jail.jailed", &jailed, &bytes, nullptr, 0) == 0) {
        result.sandboxed_ = jailed != 0;
    }
#endif
    return result;
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * Resident counts are pages. Virtual sizes use bytes except on NetBSD.
     */
    const auto record = ReadRecord();
    const long size   = sysconf(_SC_PAGESIZE);
    if (!record || size <= 0) {
        return;
    }
#if defined(__FreeBSD__)
    usage.resident_memory_bytes_ = static_cast<std::uint64_t>(record->ki_rssize) * size;
    usage.virtual_memory_bytes_  = record->ki_size;
    usage.thread_count_          = record->ki_numthreads;
#elif defined(__DragonFly__)
    usage.resident_memory_bytes_ = static_cast<std::uint64_t>(record->kp_vm_rssize) * size;
    usage.virtual_memory_bytes_  = record->kp_vm_map_size;
    usage.thread_count_          = record->kp_nthreads;
#elif defined(__NetBSD__) || defined(__OpenBSD__)
    usage.resident_memory_bytes_ = static_cast<std::uint64_t>(record->p_vm_rssize) * size;
#if defined(__NetBSD__)
    usage.virtual_memory_bytes_ = static_cast<std::uint64_t>(record->p_vm_vsize) * size;
    usage.thread_count_         = record->p_nlwps;
#else
    usage.virtual_memory_bytes_ = record->p_vm_map_size;
#endif
#else
    (void)usage;
#endif
}

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
#if defined(__OpenBSD__)
    usage.descriptor_count_ = getdtablecount();
#elif defined(__FreeBSD__) && defined(KERN_PROC_NFDS)
    /*
     * Avoid assuming that procfs is mounted on a FreeBSD installation.
     */
    int         selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_NFDS, getpid()};
    int         count      = 0;
    std::size_t bytes      = sizeof(count);
    if (sysctl(selector, 4, &count, &bytes, nullptr, 0) == 0 && count >= 0) {
        usage.descriptor_count_ = count;
    }
#else
    usage.descriptor_count_ = ReadDescriptorCount();
#endif
}

}  // namespace Detail

}  // namespace XOS::Me
