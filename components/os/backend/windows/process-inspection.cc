/**
 * @file process-inspection.cc
 * @brief Reads Win32 process identities, address space and resource counters.
 */

#include "../process-inspection.h"
#include "../../system.h"
#include "utf8.h"

#include "common/functional/scope-exit.h"

#include <array>
#include <limits>

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Decode the 64-bit 100 ns tick count represented by FILETIME.
 * @param time A Win32 wall time or cumulative duration.
 * @return Unsigned tick count.
 */
std::uint64_t TimeCount(FILETIME time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

/**
 * @brief Convert Win32 100 ns ticks to a portable time duration.
 * @param ticks Counter relative to the caller's chosen epoch.
 * @return Nanoseconds or an empty optional on overflow.
 */
std::optional<std::chrono::nanoseconds> Duration(std::uint64_t ticks) {
    if (ticks > std::numeric_limits<std::int64_t>::max() / 100) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(static_cast<std::int64_t>(ticks * 100));
}

/**
 * @brief Copy identity fields that Win32 exposes even for some protected processes.
 * @param entry One Toolhelp process entry.
 * @return Lightweight process identity.
 */
ProcessInfo ReadIdentity(const PROCESSENTRY32W& entry) {
    ProcessInfo info;
    info.pid_          = entry.th32ProcessID;
    info.parent_pid_   = entry.th32ParentProcessID;
    info.thread_count_ = entry.cntThreads;
    info.name_         = Utf8(entry.szExeFile);
    return info;
}

/**
 * @brief Walk one Toolhelp snapshot until the visitor has found the requested entry.
 * @tparam Visitor Callable accepting a borrowed process entry.
 * @param visit Return true to continue or false to stop.
 * @return Success or the native error that interrupted enumeration.
 */
template <class Visitor>
Result<void> VisitProcesses(Visitor&& visit) {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return Result<void>::Failure({static_cast<int>(GetLastError()), std::system_category()});
    }
    const XOS::Common::ScopeExit closeSnapshot([&]() noexcept { CloseHandle(snapshot); });
    PROCESSENTRY32W              entry{};
    entry.dwSize = sizeof(entry);
    for (auto found = Process32FirstW(snapshot, &entry); found;
         found      = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID && !visit(entry)) {
            return Result<void>::Success();
        }
    }
    const auto error = GetLastError();
    return error == ERROR_NO_MORE_FILES
               ? Result<void>::Success()
               : Result<void>::Failure({static_cast<int>(error), std::system_category()});
}

/**
 * @brief Read all process identities or stop at a single PID.
 * @param pid Zero for an inventory, positive for a single process.
 * @return Lightweight identities or the native snapshot error.
 */
Result<std::vector<ProcessInfo>> Snapshot(DWORD pid) {
    std::vector<ProcessInfo> processes;
    const auto               status = VisitProcesses([&](const auto& entry) {
        if (!pid || entry.th32ProcessID == pid) {
            processes.push_back(ReadIdentity(entry));
            return pid == 0;
        }
        return true;
    });
    using Return                    = Result<std::vector<ProcessInfo>>;
    return status ? Return::Success(std::move(processes)) : Return::Failure(status.GetError());
}

/**
 * @brief Sum the reserved and committed regions of a Win32 process address space.
 * @param process Handle with PROCESS_QUERY_INFORMATION.
 * @return Virtual address space in bytes, or empty if it cannot be fully queried.
 */
std::optional<std::uint64_t> ReadAddressSpace(HANDLE process) {
    if constexpr (sizeof(void*) == 4) {
        BOOL callerWow = FALSE;
        BOOL targetWow = FALSE;
        if (!IsWow64Process(GetCurrentProcess(), &callerWow) ||
            !IsWow64Process(process, &targetWow) || (callerWow && !targetWow)) {
            return std::nullopt;
        }
    }
    std::uint64_t            total = 0;
    std::uintptr_t           next  = 0;
    MEMORY_BASIC_INFORMATION region{};
    for (;;) {
        if (!VirtualQueryEx(
                process, reinterpret_cast<const void*>(next), &region, sizeof(region))) {
            return next && GetLastError() == ERROR_INVALID_PARAMETER ? std::optional(total)
                                                                     : std::nullopt;
        }
        const auto start = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        if (region.State != MEM_FREE) {
            if (region.RegionSize > UINT64_MAX - total) {
                return std::nullopt;
            }
            total += region.RegionSize;
        }
        if (region.RegionSize > UINTPTR_MAX - start) {
            return total;
        }
        if (start + region.RegionSize <= next) {
            return std::nullopt;
        }
        next = start + region.RegionSize;
    }
}

/**
 * @brief Collect readable resources from one pinned Win32 process handle.
 * @param process Native process handle.
 * @param fullAccess Whether virtual memory queries are permitted.
 * @param info Snapshot to enrich.
 */
void ReadResources(HANDLE process, bool fullAccess, ProcessInfo& info) {
    std::wstring path(MAX_PATH, L'\0');
    auto         size    = static_cast<DWORD>(path.size());
    auto         hasPath = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    if (!hasPath && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        path.resize(32768);
        size    = static_cast<DWORD>(path.size());
        hasPath = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    }
    if (hasPath) {
        const std::wstring_view value(path.data(), size);
        info.executable_ = Utf8(value);
        if (!info.name_) {
            const auto separator = value.find_last_of(L"\\/");
            info.name_           = Utf8(value.substr(separator == value.npos ? 0 : separator + 1));
        }
    }
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (GetProcessTimes(process, &creation, &exit, &kernel, &user)) {
        constexpr std::uint64_t kWindowsEpoch = 116'444'736'000'000'000;
        if (const auto count = TimeCount(creation); count >= kWindowsEpoch) {
            if (const auto timestamp = Duration(count - kWindowsEpoch)) {
                info.started_at_ = std::chrono::system_clock::time_point(
                    std::chrono::duration_cast<std::chrono::system_clock::duration>(*timestamp));
            }
        }
        info.user_cpu_time_   = Duration(TimeCount(user));
        info.system_cpu_time_ = Duration(TimeCount(kernel));
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (K32GetProcessMemoryInfo(
            process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        info.resident_memory_bytes_      = memory.WorkingSetSize;
        info.peak_resident_memory_bytes_ = memory.PeakWorkingSetSize;
        info.private_memory_bytes_       = memory.PrivateUsage;
        info.page_faults_                = memory.PageFaultCount;
    }
    if (fullAccess) {
        info.virtual_memory_bytes_ = ReadAddressSpace(process);
    }
    IO_COUNTERS io{};
    if (GetProcessIoCounters(process, &io)) {
        info.read_bytes_       = io.ReadTransferCount;
        info.written_bytes_    = io.WriteTransferCount;
        info.read_operations_  = io.ReadOperationCount;
        info.write_operations_ = io.WriteOperationCount;
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(process, &handles)) {
        info.handle_count_ = handles;
    }
}

}  // namespace

/**
 * @brief Enumerate positive Win32 process IDs and their lightweight identities.
 * @return A Toolhelp process snapshot or a native error.
 */
Result<std::vector<ProcessInfo>> ReadProcesses() {
    return Snapshot(0);
}

/**
 * @brief Read Windows process identity and accessible resources.
 * @param pid Validated positive Windows process ID.
 * @param details Whether to include resource information.
 * @return A metadata snapshot or an error when the process cannot be identified.
 */
Result<ProcessInfo> ReadProcessInfo(std::int64_t pid, bool details) {
    const auto nativePid = static_cast<DWORD>(pid);
    if (!details) {
        auto snapshot = Snapshot(nativePid);
        if (!snapshot) {
            return Result<ProcessInfo>::Failure(snapshot.GetError());
        }
        if (snapshot.GetValue().empty()) {
            return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
        }
        return Result<ProcessInfo>::Success(std::move(snapshot.GetValue().front()));
    }
    auto       process    = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, nativePid);
    const bool fullAccess = process != nullptr;
    if (!process) {
        process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, nativePid);
    }
    const auto                   openError = process ? ERROR_SUCCESS : GetLastError();
    const XOS::Common::ScopeExit closeProcess([&]() noexcept {
        if (process) {
            CloseHandle(process);
        }
    });
    auto                         snapshot = Snapshot(nativePid);
    if (!process && (!snapshot || snapshot.GetValue().empty())) {
        if (openError == ERROR_INVALID_PARAMETER) {
            return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
        }
        return Result<ProcessInfo>::Failure({static_cast<int>(openError), std::system_category()});
    }
    ProcessInfo info;
    info.pid_ = pid;
    if (snapshot && !snapshot.GetValue().empty()) {
        info = std::move(snapshot.GetValue().front());
    }
    if (process) {
        ReadResources(process, fullAccess, info);
    }
    return Result<ProcessInfo>::Success(std::move(info));
}

}  // namespace XOS::OS::Detail

namespace XOS::OS {

/**
 * @brief Read the creator PID recorded for the running Windows process.
 * @return Parent PID, or an error when the snapshot is unavailable.
 */
Result<std::int64_t> GetPpid() noexcept {
    const auto           self = GetCurrentProcessId();
    std::optional<DWORD> parent;
    const auto           status = Detail::VisitProcesses([&](const auto& entry) {
        if (entry.th32ProcessID != self) {
            return true;
        }
        parent = entry.th32ParentProcessID;
        return false;
    });
    if (!status) {
        return Result<std::int64_t>::Failure(status.GetError());
    }
    return parent ? Result<std::int64_t>::Success(*parent)
                  : Result<std::int64_t>::Failure(std::make_error_code(std::errc::no_such_process));
}

}  // namespace XOS::OS
