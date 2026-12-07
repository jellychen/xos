/**
 * @file process-inspection.cc
 * @brief Reads native sysctl process snapshots on FreeBSD and NetBSD.
 */

#include "../process-inspection.h"
#include "../detail/result.h"

#if defined(__FreeBSD__) || defined(__NetBSD__)
#include <array>
#include <limits>
#include <sys/sysctl.h>
#include <unistd.h>

#ifdef __FreeBSD__
#include <sys/user.h>
#endif

namespace XOS::OS::Detail {
namespace {

#ifdef __FreeBSD__
using NativeProcess = kinfo_proc;
#else
using NativeProcess = kinfo_proc2;
#endif

/**
 * @brief Convert resident pages to bytes using the native page size.
 * @param pages Native resident or virtual page count.
 * @return Byte count when representable.
 */
std::optional<std::uint64_t> BytesForPages(std::int64_t pages) {
    static const auto size = sysconf(_SC_PAGESIZE);
    if (size <= 0 || pages < 0 || static_cast<std::uint64_t>(pages) > UINT64_MAX / size) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(pages) * size;
}

/**
 * @brief Read the visible inventory or a selected PID through the native sysctl layout.
 * @param pid Zero for the inventory, or a positive native PID.
 * @return An owned, ABI-validated process array or a native error.
 */
Result<std::vector<NativeProcess>> ReadSnapshot(int pid) {
#ifdef __FreeBSD__
    const std::array mib{CTL_KERN, KERN_PROC, pid ? KERN_PROC_PID : KERN_PROC_PROC, pid};
    const unsigned   mibLength = pid ? 4 : 3;
#else
    std::array mib{
        CTL_KERN,
        KERN_PROC2,
        pid ? KERN_PROC_PID : KERN_PROC_ALL,
        pid,
        static_cast<int>(sizeof(NativeProcess)),
        std::numeric_limits<int>::max()};
    const auto mibLength = static_cast<unsigned>(mib.size());
#endif
    std::size_t size = 0;
    if (sysctl(mib.data(), mibLength, nullptr, &size, nullptr, 0) != 0) {
        return Result<std::vector<NativeProcess>>::Failure(ErrnoError());
    }
    std::vector<NativeProcess> records;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (size > 128 * 1024 * 1024) {
            return Result<std::vector<NativeProcess>>::Failure(
                std::make_error_code(std::errc::value_too_large));
        }
        records.resize(size / sizeof(NativeProcess) + (pid ? 1 : 32));
        size = records.size() * sizeof(NativeProcess);
#ifdef __NetBSD__
        mib[5] = static_cast<int>(records.size());
#endif
        if (sysctl(mib.data(), mibLength, records.data(), &size, nullptr, 0) == 0) {
            if (size > records.size() * sizeof(NativeProcess) || size % sizeof(NativeProcess)) {
                return Result<std::vector<NativeProcess>>::Failure(
                    std::make_error_code(std::errc::io_error));
            }
            records.resize(size / sizeof(NativeProcess));
            return Result<std::vector<NativeProcess>>::Success(std::move(records));
        }
        if (errno != ENOMEM || pid) {
            return Result<std::vector<NativeProcess>>::Failure(ErrnoError());
        }
        size = records.size() * sizeof(NativeProcess) * 2;
    }
    return Result<std::vector<NativeProcess>>::Failure(
        std::make_error_code(std::errc::resource_unavailable_try_again));
}

/**
 * @brief Map the kernel process record without combining observations from different PIDs.
 * @param native One native process snapshot.
 * @param details Whether to expose its detailed resource fields.
 * @return Portable process record.
 */
ProcessInfo Convert(const NativeProcess& native, bool details) {
    ProcessInfo info;
#ifdef __FreeBSD__
    info.pid_        = native.ki_pid;
    info.parent_pid_ = native.ki_ppid;
    info.user_id_    = native.ki_ruid;
    info.group_id_   = native.ki_rgid;
    const auto name  = std::string_view(native.ki_comm, sizeof(native.ki_comm));
    if (native.ki_numthreads >= 0) {
        info.thread_count_ = native.ki_numthreads;
    }
    if (details) {
        info.resident_memory_bytes_ = BytesForPages(native.ki_rssize);
        info.virtual_memory_bytes_  = native.ki_size;
        const auto& usage           = native.ki_rusage;
        info.user_cpu_time_         = std::chrono::seconds(usage.ru_utime.tv_sec) +
                              std::chrono::microseconds(usage.ru_utime.tv_usec);
        info.system_cpu_time_ = std::chrono::seconds(usage.ru_stime.tv_sec) +
                                std::chrono::microseconds(usage.ru_stime.tv_usec);
        info.minor_page_faults_            = usage.ru_minflt;
        info.major_page_faults_            = usage.ru_majflt;
        info.voluntary_context_switches_   = usage.ru_nvcsw;
        info.involuntary_context_switches_ = usage.ru_nivcsw;
        info.started_at_                   = std::chrono::system_clock::time_point(
            std::chrono::seconds(native.ki_start.tv_sec) +
            std::chrono::microseconds(native.ki_start.tv_usec));
    }
#else
    info.pid_          = native.p_pid;
    info.parent_pid_   = native.p_ppid;
    info.user_id_      = native.p_ruid;
    info.group_id_     = native.p_rgid;
    info.thread_count_ = native.p_nlwps;
    const auto name    = std::string_view(native.p_comm, sizeof(native.p_comm));
    if (details) {
        info.resident_memory_bytes_ = BytesForPages(native.p_vm_rssize);
        info.virtual_memory_bytes_  = BytesForPages(native.p_vm_vsize);
        if (native.p_uvalid) {
            info.user_cpu_time_ = std::chrono::seconds(native.p_uutime_sec) +
                                  std::chrono::microseconds(native.p_uutime_usec);
            info.system_cpu_time_ = std::chrono::seconds(native.p_ustime_sec) +
                                    std::chrono::microseconds(native.p_ustime_usec);
            info.minor_page_faults_            = native.p_uru_minflt;
            info.major_page_faults_            = native.p_uru_majflt;
            info.voluntary_context_switches_   = native.p_uru_nvcsw;
            info.involuntary_context_switches_ = native.p_uru_nivcsw;
            info.started_at_                   = std::chrono::system_clock::time_point(
                std::chrono::seconds(native.p_ustart_sec) +
                std::chrono::microseconds(native.p_ustart_usec));
        }
    }
#endif
    if (const auto text = name.substr(0, name.find('\0')); !text.empty()) {
        info.name_ = text;
    }
    return info;
}

}  // namespace

/**
 * @brief Enumerate visible processes through one kernel inventory.
 * @return Lightweight process records or a sysctl error.
 */
Result<std::vector<ProcessInfo>> ReadProcesses() {
    const auto snapshot = ReadSnapshot(0);
    if (!snapshot) {
        return Result<std::vector<ProcessInfo>>::Failure(snapshot.GetError());
    }
    std::vector<ProcessInfo> processes;
    processes.reserve(snapshot.GetValue().size());
    for (const auto& native : snapshot.GetValue()) {
        auto info = Convert(native, false);
        if (info.pid_ > 0) {
            processes.push_back(std::move(info));
        }
    }
    return Result<std::vector<ProcessInfo>>::Success(std::move(processes));
}

/**
 * @brief Read one BSD process using its native sysctl record.
 * @param pid Positive validated native PID.
 * @param details Whether to include available resource information.
 * @return The process snapshot or a sysctl error.
 */
Result<ProcessInfo> ReadProcessInfo(std::int64_t pid, bool details) {
    const auto snapshot = ReadSnapshot(static_cast<int>(pid));
    if (!snapshot) {
        return Result<ProcessInfo>::Failure(snapshot.GetError());
    }
    if (snapshot.GetValue().empty()) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
    }
    return Result<ProcessInfo>::Success(Convert(snapshot.GetValue().front(), details));
}

}  // namespace XOS::OS::Detail

#endif
