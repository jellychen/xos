/**
 * @file process-inspection.cc
 * @brief Reads Win32 process identities, address space and resource counters.
 */

#include "../process-inspection.h"

#include "common/functional/scope-exit.h"

#include <array>
#include <limits>

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Format a wide process name or path in UTF-8.
 * @param text Native Win32 wide text without its terminator.
 * @return Owned UTF-8 or an empty optional when the text cannot be converted.
 */
std::optional<std::string> Utf8(std::wstring_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    const auto size   = static_cast<int>(text.size());
    const auto length = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return std::nullopt;
    }
    std::string value(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            size,
            value.data(),
            length,
            nullptr,
            nullptr) != length) {
        return std::nullopt;
    }
    return value;
}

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
 * @brief Read all process snapshots or stop at the selected PID.
 * @param pid Zero for an inventory, positive to stop at a matching PID.
 * @return Lightweight process identities or the native snapshot error.
 */
Result<std::vector<ProcessInfo>> Snapshot(DWORD pid) {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return Result<std::vector<ProcessInfo>>::Failure(
            {static_cast<int>(GetLastError()), std::system_category()});
    }
    const XOS::Common::ScopeExit closeSnapshot([&]() noexcept { CloseHandle(snapshot); });
    std::vector<ProcessInfo>     processes;
    PROCESSENTRY32W              entry{};
    entry.dwSize = sizeof(entry);
    for (auto found = Process32FirstW(snapshot, &entry); found;
         found      = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID && (!pid || pid == entry.th32ProcessID)) {
            processes.push_back(ReadIdentity(entry));
            if (pid) {
                return Result<std::vector<ProcessInfo>>::Success(std::move(processes));
            }
        }
    }
    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES) {
        return Result<std::vector<ProcessInfo>>::Failure(
            {static_cast<int>(error), std::system_category()});
    }
    return Result<std::vector<ProcessInfo>>::Success(std::move(processes));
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
