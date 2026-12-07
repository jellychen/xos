/**
 * @file process-inspection.cc
 * @brief Reads macOS process snapshots and resource counters through libproc.
 */

#include "process-inventory.h"
#include "../process-inspection.h"
#include "../detail/result.h"

#include <algorithm>
#include <array>
#include <libproc.h>
#include <limits>
#include <mach/mach_time.h>
#include <sys/proc.h>
#include <sys/resource.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Convert libproc task timing from Mach ticks to nanoseconds.
 * @param ticks Raw native task counter.
 * @return CPU duration when representable.
 */
std::optional<std::chrono::nanoseconds> Duration(std::uint64_t ticks) {
    static const auto scale = [] {
        mach_timebase_info_data_t info{};
        mach_timebase_info(&info);
        return info;
    }();
    if (!scale.denom) {
        return std::nullopt;
    }
    const auto value = static_cast<long double>(ticks) * scale.numer / scale.denom;
    if (value >= std::numeric_limits<std::int64_t>::max()) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(static_cast<std::int64_t>(value));
}

/**
 * @brief Copy the readable core identity of a process.
 * @param native BSD process information captured by libproc.
 * @return Portable snapshot with native accounting fields absent.
 */
ProcessInfo ReadIdentity(const proc_bsdinfo& native) {
    ProcessInfo info;
    info.pid_              = native.pbi_pid;
    info.parent_pid_       = native.pbi_ppid;
    info.user_id_          = native.pbi_ruid;
    info.group_id_         = native.pbi_rgid;
    info.descriptor_count_ = native.pbi_nfiles;
    if (native.pbi_start_tvsec < 8'000'000'000 && native.pbi_start_tvusec < 1'000'000) {
        info.started_at_ = std::chrono::system_clock::time_point(
            std::chrono::seconds(native.pbi_start_tvsec) +
            std::chrono::microseconds(native.pbi_start_tvusec));
    }
    const auto name = native.pbi_name[0]
                          ? std::string_view(native.pbi_name, sizeof(native.pbi_name))
                          : std::string_view(native.pbi_comm, sizeof(native.pbi_comm));
    if (const auto text = name.substr(0, name.find('\0')); !text.empty()) {
        info.name_ = text;
    }
    switch (native.pbi_status) {
    case SIDL:   info.state_ = "idle"; break;
    case SRUN:   info.state_ = "running"; break;
    case SSLEEP: info.state_ = "sleeping"; break;
    case SSTOP:  info.state_ = "stopped"; break;
    case SZOMB:  info.state_ = "zombie"; break;
    }
    return info;
}

/**
 * @brief Read peak footprint and storage I/O using the richest runtime-supported version.
 * @param pid Positive native process ID.
 * @param info Snapshot to enrich.
 */
void ReadResources(pid_t pid, ProcessInfo& info) {
    rusage_info_v4 current{};
    if (proc_pid_rusage(pid, RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&current)) == 0) {
        info.physical_footprint_bytes_      = current.ri_phys_footprint;
        info.peak_physical_footprint_bytes_ = current.ri_lifetime_max_phys_footprint;
        info.read_bytes_                    = current.ri_diskio_bytesread;
        info.written_bytes_                 = current.ri_diskio_byteswritten;
        return;
    }
    rusage_info_v2 legacy{};
    if (proc_pid_rusage(pid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&legacy)) == 0) {
        info.physical_footprint_bytes_ = legacy.ri_phys_footprint;
        info.read_bytes_               = legacy.ri_diskio_bytesread;
        info.written_bytes_            = legacy.ri_diskio_byteswritten;
    }
}

}  // namespace

/**
 * @brief Enumerate the current macOS process ID snapshot with room for process churn.
 * @return Positive process IDs or a native error.
 */
Result<std::vector<pid_t>> ListMacPids() {
    errno               = 0;
    const auto estimate = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (estimate <= 0 || estimate > std::numeric_limits<int>::max() / 32) {
        return Result<std::vector<pid_t>>::Failure(ErrnoError());
    }
    std::vector<pid_t> pids(static_cast<std::size_t>(estimate) / sizeof(pid_t) + 128);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto capacity = static_cast<int>(pids.size() * sizeof(pid_t));
        errno               = 0;
        const auto bytes    = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), capacity);
        if (bytes <= 0) {
            return Result<std::vector<pid_t>>::Failure(ErrnoError());
        }
        if (bytes < capacity - static_cast<int>(sizeof(pid_t))) {
            pids.resize(static_cast<std::size_t>(bytes) / sizeof(pid_t));
            std::erase_if(pids, [](pid_t pid) { return pid <= 0; });
            return Result<std::vector<pid_t>>::Success(std::move(pids));
        }
        pids.resize(pids.size() * 2);
    }
    return Result<std::vector<pid_t>>::Failure(
        std::make_error_code(std::errc::resource_unavailable_try_again));
}

/**
 * @brief Collect lightweight identities from macOS process inventory.
 * @return Accessible records and PIDs for protected processes.
 */
Result<std::vector<ProcessInfo>> ReadProcesses() {
    const auto pids = ListMacPids();
    if (!pids) {
        return Result<std::vector<ProcessInfo>>::Failure(pids.GetError());
    }
    std::vector<ProcessInfo> processes;
    processes.reserve(pids.GetValue().size());
    for (const auto pid : pids.GetValue()) {
        proc_bsdinfo info{};
        errno = 0;
        if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info)) {
            processes.push_back(ReadIdentity(info));
        } else if (errno != ESRCH && errno != ENOENT) {
            ProcessInfo protectedProcess;
            protectedProcess.pid_ = pid;
            processes.push_back(std::move(protectedProcess));
        }
    }
    return Result<std::vector<ProcessInfo>>::Success(std::move(processes));
}

/**
 * @brief Read macOS process identity and available task, memory and storage counters.
 * @param pid Validated positive native process ID.
 * @param details Whether to include resource information.
 * @return A process snapshot or a native error.
 */
Result<ProcessInfo> ReadProcessInfo(std::int64_t pid, bool details) {
    const auto       nativePid = static_cast<pid_t>(pid);
    proc_taskallinfo native{};
    errno = 0;
    const auto hasTask =
        details &&
        proc_pidinfo(nativePid, PROC_PIDTASKALLINFO, 0, &native, sizeof(native)) == sizeof(native);
    if (!hasTask) {
        errno = 0;
        if (proc_pidinfo(nativePid, PROC_PIDTBSDINFO, 0, &native.pbsd, sizeof(native.pbsd)) !=
            sizeof(native.pbsd)) {
            return Result<ProcessInfo>::Failure(ErrnoError());
        }
    }
    auto info = ReadIdentity(native.pbsd);
    if (!details) {
        return Result<ProcessInfo>::Success(std::move(info));
    }
    if (hasTask) {
        info.user_cpu_time_         = Duration(native.ptinfo.pti_total_user);
        info.system_cpu_time_       = Duration(native.ptinfo.pti_total_system);
        info.resident_memory_bytes_ = native.ptinfo.pti_resident_size;
        info.virtual_memory_bytes_  = native.ptinfo.pti_virtual_size;
        if (native.ptinfo.pti_threadnum >= 0) {
            info.thread_count_ = native.ptinfo.pti_threadnum;
        }
        if (native.ptinfo.pti_faults >= 0) {
            info.page_faults_ = native.ptinfo.pti_faults;
        }
    }
    std::array<char, PROC_PIDPATHINFO_MAXSIZE> path{};
    const auto length = proc_pidpath(nativePid, path.data(), path.size());
    if (length > 0 && static_cast<std::size_t>(length) <= path.size()) {
        const std::string_view text(path.data(), static_cast<std::size_t>(length));
        info.executable_ = text.substr(0, text.find('\0'));
    }
    ReadResources(nativePid, info);

    // The auxiliary PID-based queries must still refer to the process captured above.
    proc_bsdinfo confirmed{};
    errno = 0;
    if (proc_pidinfo(nativePid, PROC_PIDTBSDINFO, 0, &confirmed, sizeof(confirmed)) !=
        sizeof(confirmed)) {
        return Result<ProcessInfo>::Failure(ErrnoError());
    }
    if (confirmed.pbi_start_tvsec != native.pbsd.pbi_start_tvsec ||
        confirmed.pbi_start_tvusec != native.pbsd.pbi_start_tvusec) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
    }
    return Result<ProcessInfo>::Success(std::move(info));
}

}  // namespace XOS::OS::Detail
