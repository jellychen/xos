/**
 * @file process.mm
 * @brief Enumerates processes and reads process resources through macOS libproc.
 */

#include "../../backend-internal.h"
#include "../../process-native.h"

#include <libproc.h>
#include <sys/sysctl.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <limits>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Reads the kernel clock frequency used by libproc task counters.
 * @return Mach ticks per second, or zero when the kernel does not expose the frequency.
 */
std::uint64_t Timebase() {
    std::uint64_t frequency = 0;
    std::size_t   size      = sizeof(frequency);
    return sysctlbyname("hw.tbfrequency", &frequency, &size, nullptr, 0) == 0 &&
                   size == sizeof(frequency)
               ? frequency
               : 0;
}

/**
 * @brief Converts libproc counters from the native clock to nanoseconds.
 * @param ticks Raw Mach time counter from libproc.
 * @param frequency Kernel tick frequency from hw.tbfrequency.
 * @return A representable duration or an empty value.
 */
std::optional<std::chrono::nanoseconds> Duration(std::uint64_t ticks, std::uint64_t frequency) {
    if (!frequency) {
        return std::nullopt;
    }
    const long double nanos = static_cast<long double>(ticks) * 1'000'000'000 / frequency;
    if (nanos >= std::numeric_limits<std::int64_t>::max()) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(static_cast<std::int64_t>(nanos));
}

/**
 * @brief Reads one PID through libproc and preserves identity information when task counters fail.
 * @param pid Positive native process identifier.
 * @param frequency Kernel clock frequency used for task timing.
 * @return Process record or an error when BSD process metadata is inaccessible.
 */
Result<ProcessInfo> ReadProcess(pid_t pid, std::uint64_t frequency) {
    proc_taskallinfo native{};
    const bool       hasTask =
        proc_pidinfo(pid, PROC_PIDTASKALLINFO, 0, &native, sizeof(native)) == sizeof(native);
    if (!hasTask && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &native.pbsd, sizeof(native.pbsd)) !=
                        sizeof(native.pbsd)) {
        if (errno == EACCES || errno == EPERM) {
            return Error{ErrorCode::PERMISSION_DENIED, "The macOS process is protected"};
        }
        return Unavailable("The macOS process is no longer visible");
    }
    ProcessInfo process;
    process.pid_        = native.pbsd.pbi_pid;
    process.parent_pid_ = native.pbsd.pbi_ppid;
    process.user_id_    = native.pbsd.pbi_ruid;
    if (native.pbsd.pbi_start_tvsec < 9'000'000'000 && native.pbsd.pbi_start_tvusec < 1'000'000) {
        process.started_at_ = std::chrono::system_clock::time_point(
            std::chrono::seconds(native.pbsd.pbi_start_tvsec) +
            std::chrono::microseconds(native.pbsd.pbi_start_tvusec));
    }
    const std::string_view name =
        native.pbsd.pbi_name[0]
            ? std::string_view(
                  native.pbsd.pbi_name, strnlen(native.pbsd.pbi_name, sizeof(native.pbsd.pbi_name)))
            : std::string_view(
                  native.pbsd.pbi_comm,
                  strnlen(native.pbsd.pbi_comm, sizeof(native.pbsd.pbi_comm)));
    if (!name.empty() && ValidNativeText(name)) {
        process.name_ = name;
    }
    if (hasTask) {
        process.user_cpu_time_         = Duration(native.ptinfo.pti_total_user, frequency);
        process.system_cpu_time_       = Duration(native.ptinfo.pti_total_system, frequency);
        process.resident_memory_bytes_ = native.ptinfo.pti_resident_size;
        if (native.ptinfo.pti_threadnum >= 0) {
            process.thread_count_ = static_cast<std::uint32_t>(native.ptinfo.pti_threadnum);
        }
    }
    std::array<char, PROC_PIDPATHINFO_MAXSIZE> path{};
    if (proc_pidpath(pid, path.data(), path.size()) > 0 && path.front() == '/') {
        process.executable_ = std::string_view(path.data(), strnlen(path.data(), path.size()));
    }
    return process;
}

}  // namespace

/**
 * @brief Checks whether libproc can obtain the process inventory size.
 * @return Current availability of macOS process enumeration.
 */
Availability NativeProcessAvailability() {
    return proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0) > 0 ? Availability::AVAILABLE
                                                           : Availability::UNAVAILABLE;
}

/**
 * @brief Reads the process currently associated with the request's PID.
 * @param pid Native process identifier within the libproc range.
 * @return Process metadata or an error.
 */
Result<ProcessInfo> ReadNativeProcess(std::uint32_t pid) {
    if (pid > static_cast<std::uint32_t>(std::numeric_limits<pid_t>::max())) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "The process identifier is outside the macOS range"};
    }
    return ReadProcess(static_cast<pid_t>(pid), Timebase());
}

/**
 * @brief Takes a libproc PID snapshot and enriches the records the session can read.
 * @return Visible process records or a native enumeration error.
 */
Result<std::vector<ProcessInfo>> ReadNativeProcesses() {
    const int estimate = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (estimate <= 0 || estimate > std::numeric_limits<int>::max() / 16) {
        return Unavailable("Could not size the macOS process inventory");
    }
    std::vector<pid_t> pids(estimate / sizeof(pid_t) + 128);
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        const int capacity = static_cast<int>(pids.size() * sizeof(pid_t));
        const int bytes    = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), capacity);
        if (bytes <= 0) {
            return Unavailable("Could not read the macOS process inventory");
        }
        if (bytes >= capacity) {
            pids.resize(pids.size() * 2);
            continue;
        }
        pids.resize(bytes / sizeof(pid_t));
        std::vector<ProcessInfo> processes;
        processes.reserve(pids.size());
        const auto frequency = Timebase();
        for (const auto pid : pids) {
            if (pid <= 0) {
                continue;
            }
            auto details = ReadProcess(pid, frequency);
            if (auto* process = std::get_if<ProcessInfo>(&details)) {
                processes.push_back(std::move(*process));
            } else if (std::get<Error>(details).code_ == ErrorCode::PERMISSION_DENIED) {
                ProcessInfo protectedProcess;
                protectedProcess.pid_ = static_cast<std::uint32_t>(pid);
                processes.push_back(std::move(protectedProcess));
            }
        }
        return processes;
    }
    return Unavailable("The macOS process inventory changed during enumeration");
}

}  // namespace XOS::Platform::Internal
