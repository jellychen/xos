/**
 * @file process-inspection.cc
 * @brief Validates process queries and supplies portable control and fallbacks.
 */

#include "backend/process-inspection.h"
#include "backend/detail/result.h"

#include "system.h"

#include <algorithm>
#include <limits>

#ifdef NXR_OS_HAS_WINDOWS_CRT
#include <windows.h>
#elif defined(NXR_OS_HAS_POSIX)
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef __APPLE__
#include <cstdlib>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#endif
#endif

namespace XOS::OS {
namespace {

#ifdef NXR_OS_HAS_WINDOWS_CRT
using NativePid = DWORD;
#else
using NativePid = int;
#endif

/**
 * @brief Prevent invalid PIDs from narrowing or selecting a process group.
 * @param pid Caller-supplied process ID.
 * @return True for a positive process ID representable by the native API.
 */
bool IsValidPid(std::int64_t pid) noexcept {
    return pid > 0 && pid <= std::numeric_limits<NativePid>::max();
}

#if defined(__APPLE__) && defined(NXR_OS_HAS_POSIX)
/**
 * @brief Collect details of the current task using APIs available inside Apple app sandboxes.
 * @param info Snapshot to supplement with the program name, path and memory counters.
 */
void ReadAppleTask(ProcessInfo& info) {
    if (const auto* name = getprogname(); name && *name) {
        info.name_ = name;
    }
    std::uint32_t size = 0;
    if (_NSGetExecutablePath(nullptr, &size) == -1 && size > 1) {
        std::string path(size, '\0');
        if (_NSGetExecutablePath(path.data(), &size) == 0) {
            path.resize(path.size() - 1);
            info.executable_ = std::move(path);
        }
    }

    task_vm_info_data_t    memory{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) !=
            KERN_SUCCESS ||
        count < TASK_VM_INFO_REV0_COUNT) {
        /* Older kernels may only expose the basic task memory counters. */
        mach_task_basic_info basic{};
        count = MACH_TASK_BASIC_INFO_COUNT;
        if (task_info(
                mach_task_self(),
                MACH_TASK_BASIC_INFO,
                reinterpret_cast<task_info_t>(&basic),
                &count) == KERN_SUCCESS &&
            count == MACH_TASK_BASIC_INFO_COUNT) {
            info.resident_memory_bytes_      = basic.resident_size;
            info.peak_resident_memory_bytes_ = basic.resident_size_max;
            info.virtual_memory_bytes_       = basic.virtual_size;
        }
        return;
    }
    info.resident_memory_bytes_      = memory.resident_size;
    info.peak_resident_memory_bytes_ = memory.resident_size_peak;
    info.virtual_memory_bytes_       = memory.virtual_size;
    if (count >= TASK_VM_INFO_REV1_COUNT) {
        info.physical_footprint_bytes_ = memory.phys_footprint;
    }
    if (count >= TASK_VM_INFO_REV3_COUNT && memory.ledger_phys_footprint_peak >= 0) {
        info.peak_physical_footprint_bytes_ = memory.ledger_phys_footprint_peak;
    }
}
#endif

}  // namespace

/**
 * @brief Enumerate visible processes in deterministic PID order.
 * @return A lightweight process inventory or an error.
 */
Result<std::vector<ProcessInfo>> ListProcesses() {
#ifdef NXR_OS_HAS_PROCESS_INVENTORY
    auto processes = Detail::ReadProcesses();
    if (processes) {
        std::ranges::sort(processes.GetValue(), {}, &ProcessInfo::pid_);
    }
    return processes;
#else
    return Detail::Unsupported<std::vector<ProcessInfo>>();
#endif
}

/**
 * @brief Read a single process with the best resource provider available.
 * @param pid Positive native process ID.
 * @return Accessible process details or an error.
 */
Result<ProcessInfo> GetProcessInfo(std::int64_t pid) {
    if (!IsValidPid(pid)) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_PROCESS_INVENTORY
    auto native = Detail::ReadProcessInfo(pid, true);
#ifdef NXR_OS_HAS_POSIX
    if (native ||
        (!IsUnsupported(native.GetError()) && native.GetError() != std::errc::permission_denied &&
         native.GetError() != std::errc::operation_not_permitted) ||
        pid != getpid()) {
        return native;
    }
#else
    return native;
#endif
#endif
#ifdef NXR_OS_HAS_POSIX
    const auto current = GetPid();
    if (!current || current.GetValue() != pid) {
        return Detail::Unsupported<ProcessInfo>();
    }
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return Result<ProcessInfo>::Failure(Detail::ErrnoError());
    }
    ProcessInfo info;
    info.pid_      = pid;
    info.user_id_  = getuid();
    info.group_id_ = getgid();
    if (auto parent = GetPpid()) {
        info.parent_pid_ = parent.GetValue();
    }
    info.user_cpu_time_ = std::chrono::seconds(usage.ru_utime.tv_sec) +
                          std::chrono::microseconds(usage.ru_utime.tv_usec);
    info.system_cpu_time_ = std::chrono::seconds(usage.ru_stime.tv_sec) +
                            std::chrono::microseconds(usage.ru_stime.tv_usec);
    if (usage.ru_minflt >= 0 && usage.ru_majflt >= 0) {
        info.minor_page_faults_ = static_cast<std::uint64_t>(usage.ru_minflt);
        info.major_page_faults_ = static_cast<std::uint64_t>(usage.ru_majflt);
        info.page_faults_       = *info.minor_page_faults_ + *info.major_page_faults_;
    }
    if (usage.ru_nvcsw >= 0) {
        info.voluntary_context_switches_ = usage.ru_nvcsw;
    }
    if (usage.ru_nivcsw >= 0) {
        info.involuntary_context_switches_ = usage.ru_nivcsw;
    }
#ifdef __linux__
    if (usage.ru_maxrss >= 0 && static_cast<std::uint64_t>(usage.ru_maxrss) <= UINT64_MAX / 1024) {
        info.peak_resident_memory_bytes_ = static_cast<std::uint64_t>(usage.ru_maxrss) * 1024;
    }
#endif
#ifdef __APPLE__
    ReadAppleTask(info);
#endif
    return Result<ProcessInfo>::Success(std::move(info));
#else
    return Detail::Unsupported<ProcessInfo>();
#endif
}

/**
 * @brief Resolve the current parent from a lightweight child observation.
 * @param pid Positive native child process ID.
 * @return Parent process details or the error that prevented the lookup.
 */
Result<ProcessInfo> GetParentProcessInfo(std::int64_t pid) {
    if (!IsValidPid(pid)) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_PROCESS_INVENTORY
    const auto child = Detail::ReadProcessInfo(pid, false);
    if (!child) {
        return Result<ProcessInfo>::Failure(child.GetError());
    }
    const auto parent = child.GetValue().parent_pid_;
    if (!parent) {
        return Detail::Unsupported<ProcessInfo>();
    }
    if (!*parent) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
    }
    return Detail::ReadProcessInfo(*parent, true);
#else
    return Detail::Unsupported<ProcessInfo>();
#endif
}

/**
 * @brief Force termination without assigning process-group semantics to the PID.
 * @param pid Positive native process ID.
 * @return The native result of requesting termination.
 */
Result<void> ForceTerminateProcess(std::int64_t pid) noexcept {
    if (!IsValidPid(pid)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_WINDOWS_CRT
    const auto process = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        const auto error = GetLastError();
        if (error == ERROR_INVALID_PARAMETER) {
            return Result<void>::Failure(std::make_error_code(std::errc::no_such_process));
        }
        return Result<void>::Failure({static_cast<int>(error), std::system_category()});
    }
    const auto terminated = TerminateProcess(process, 1);
    const auto code       = terminated ? ERROR_SUCCESS : GetLastError();
    CloseHandle(process);
    return terminated ? Result<void>::Success()
                      : Result<void>::Failure({static_cast<int>(code), std::system_category()});
#elif defined(NXR_OS_HAS_POSIX)
    return Detail::CheckStatus(kill(static_cast<pid_t>(pid), SIGKILL));
#else
    return Detail::Unsupported<void>();
#endif
}

}  // namespace XOS::OS
