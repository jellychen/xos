/**
 * @file process.cc
 * @brief Reads Linux task metadata and sets the thread group leader's name and CPU mask.
 */

#include "../../native.h"

#include <fstream>
#include <limits>
#include <sstream>

#include <fcntl.h>
#include <sched.h>
#include <unistd.h>

namespace XOS::Me {

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    /*
     * The kernel appends one newline even when the task name contains newlines.
     */
    std::ifstream input("/proc/self/comm");
    std::string   name;
    if (!std::getline(input, name, '\0') || name.empty()) {
        return std::nullopt;
    }
    if (name.back() == '\n') {
        name.pop_back();
    }
    return name;
}

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name) {
    /*
     * Writing the leader's comm also works from a worker in the same group.
     * Reject names that would be silently truncated by TASK_COMM_LEN.
     */
    if (name.empty() || name.size() > 15 || name.find('\0') != name.npos) {
        return false;
    }

    /*
     * No allocation or exception can intervene between open and close.
     */
    const int descriptor = open("/proc/self/comm", O_WRONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return false;
    }
    const auto written = write(descriptor, name.data(), name.size());
    close(descriptor);
    return written == static_cast<ssize_t>(name.size());
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * Read through the final parenthesis because comm can contain spaces,
     * parentheses and even line breaks. Field 22 is ticks since boot.
     */
    std::ifstream stat("/proc/self/stat");
    std::string   record;
    if (!std::getline(stat, record, '\0')) {
        return std::nullopt;
    }
    const auto end = record.rfind(')');
    if (end == record.npos) {
        return std::nullopt;
    }

    /*
     * Skip fields 3 through 21 without interpreting their signedness.
     */
    std::istringstream fields(record.substr(end + 1));
    std::string        skipped;
    for (int field = 3; field < 22; ++field) {
        if (!(fields >> skipped)) {
            return std::nullopt;
        }
    }

    /*
     * Match the kernel's boot-relative clock, including suspend time.
     */
    std::uint64_t ticks     = 0;
    const long    frequency = sysconf(_SC_CLK_TCK);
    timespec      boot{};
    if (!(fields >> ticks) || frequency <= 0 || clock_gettime(CLOCK_BOOTTIME, &boot) != 0) {
        return std::nullopt;
    }
    const auto elapsed = std::chrono::seconds(boot.tv_sec) + std::chrono::nanoseconds(boot.tv_nsec);
    const auto start   = std::chrono::seconds(ticks / frequency) +
                       std::chrono::nanoseconds((ticks % frequency) * 1'000'000'000 / frequency);
    return std::chrono::system_clock::now() -
           std::chrono::duration_cast<std::chrono::system_clock::duration>(elapsed - start);
}

/**
 * @brief Reads the process affinity mask. Linux addresses the thread group leader.
 * @return Owned CPU indices, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<CpuSet> GetCpuAffinity() {
    /*
     * Always target the leader so polling from a worker has the same meaning.
     */
    cpu_set_t mask{};
    if (sched_getaffinity(getpid(), sizeof(mask), &mask) != 0) {
        return std::nullopt;
    }

    /*
     * CPU IDs need not be contiguous inside a cpuset.
     */
    CpuSet result;
    for (unsigned cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (CPU_ISSET(cpu, &mask)) {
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
     * Validate every index before allowing the kernel to change the leader's mask.
     */
    cpu_set_t mask{};
    for (const unsigned cpu : cpus) {
        if (cpu >= CPU_SETSIZE) {
            return false;
        }
        CPU_SET(cpu, &mask);
    }
    return !cpus.empty() && sched_setaffinity(getpid(), sizeof(mask), &mask) == 0;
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
     * Thread counts are per process. Other status lines may contain nonnumeric text.
     */
    std::ifstream status("/proc/self/status");
    std::string   key;
    std::uint64_t value = 0;
    while (status >> key) {
        if (key == "Threads:" && status >> value) {
            usage.thread_count_ = value;
            break;
        }
        status.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }

    /*
     * Select storage traffic rather than bytes copied through read and write calls.
     */
    std::ifstream io("/proc/self/io");
    while (io >> key >> value) {
        if (key == "read_bytes:") {
            usage.read_bytes_ = value;
        } else if (key == "write_bytes:") {
            usage.written_bytes_ = value;
        }
    }
}

}  // namespace Detail

}  // namespace XOS::Me
