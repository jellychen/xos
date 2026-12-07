/**
 * @file process.cc
 * @brief Enumerates Windows processes and queries accessible metadata through Win32.
 */

#include "observation.h"
#include "status-error.h"
#include "handle.h"
#include "../../process-native.h"

#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <psapi.h>
#include <tlhelp32.h>

#include <limits>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Converts a two-word Windows file time into a numeric 100 ns counter.
 * @param time Creation or CPU time returned by GetProcessTimes.
 * @return Count of 100 ns units.
 */
std::uint64_t FileTimeCount(FILETIME time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

/**
 * @brief Converts Windows CPU time into a portable duration.
 * @param time CPU time in FILETIME representation.
 * @return Duration when representable or an empty value.
 */
std::optional<std::chrono::nanoseconds> CpuDuration(FILETIME time) {
    const auto count = FileTimeCount(time);
    if (count > std::numeric_limits<std::int64_t>::max() / 100) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(static_cast<std::int64_t>(count) * 100);
}

/**
 * @brief Enriches one Toolhelp process record without requesting elevated access.
 * @param entry One process from the current Toolhelp snapshot.
 * @return Process metadata with protected fields left empty.
 */
ProcessInfo ReadProcess(const PROCESSENTRY32W& entry) {
    ProcessInfo info;
    info.pid_          = entry.th32ProcessID;
    info.parent_pid_   = entry.th32ParentProcessID;
    info.thread_count_ = entry.cntThreads;
    if (entry.szExeFile[0]) {
        info.name_ = WindowsStatusUtf8(entry.szExeFile);
    }
    const Handle query{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, info.pid_)};
    if (!query.value_) {
        return info;
    }
    std::wstring image(MAX_PATH, L'\0');
    DWORD        size    = static_cast<DWORD>(image.size());
    bool         hasPath = QueryFullProcessImageNameW(query.value_, 0, image.data(), &size);
    if (!hasPath && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        image.resize(32768);
        size    = static_cast<DWORD>(image.size());
        hasPath = QueryFullProcessImageNameW(query.value_, 0, image.data(), &size);
    }
    if (hasPath) {
        image.resize(size);
        info.executable_ = std::move(image);
    }
    FILETIME started{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(query.value_, &started, &exited, &kernel, &user)) {
        constexpr std::uint64_t kEpochOffset = 116444736000000000;
        const auto              stamp        = FileTimeCount(started);
        if (stamp >= kEpochOffset &&
            stamp - kEpochOffset <= std::numeric_limits<std::int64_t>::max() / 100) {
            info.started_at_ = std::chrono::system_clock::time_point(
                std::chrono::duration_cast<std::chrono::system_clock::duration>(
                    std::chrono::nanoseconds((stamp - kEpochOffset) * 100)));
        }
        info.user_cpu_time_   = CpuDuration(user);
        info.system_cpu_time_ = CpuDuration(kernel);
    }
    PROCESS_MEMORY_COUNTERS memory{};
    if (K32GetProcessMemoryInfo(query.value_, &memory, sizeof(memory))) {
        info.resident_memory_bytes_ = memory.WorkingSetSize;
    }
    return info;
}

/**
 * @brief Walks the Toolhelp process list, optionally selecting one requested PID.
 * @param pid Requested process, or zero to enumerate all positive PIDs.
 * @return Accessible Toolhelp records or a native snapshot error.
 */
Result<std::vector<ProcessInfo>> ReadSnapshot(std::uint32_t pid) {
    const Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    if (snapshot.value_ == INVALID_HANDLE_VALUE) {
        return WindowsStatusError(GetLastError());
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::vector<ProcessInfo> processes;
    for (BOOL more = Process32FirstW(snapshot.value_, &entry); more;
         more      = Process32NextW(snapshot.value_, &entry)) {
        if (entry.th32ProcessID && (!pid || pid == entry.th32ProcessID)) {
            processes.push_back(ReadProcess(entry));
            if (pid) {
                return processes;
            }
        }
    }
    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES) {
        return WindowsStatusError(error);
    }
    return processes;
}

}  // namespace

/**
 * @brief Reports availability of the Win32 process enumeration API.
 * @return Available on the Windows desktop target.
 */
Availability NativeProcessAvailability() {
    return Availability::AVAILABLE;
}

/**
 * @brief Takes a process snapshot in the current Win32 execution context.
 * @return Visible process records or a native snapshot error.
 */
Result<std::vector<ProcessInfo>> ReadNativeProcesses() {
    return ReadSnapshot(0);
}

/**
 * @brief Looks up one process in the current Windows Toolhelp snapshot.
 * @param pid Positive process ID to find.
 * @return Process metadata or a snapshot or process availability error.
 */
Result<ProcessInfo> ReadNativeProcess(std::uint32_t pid) {
    auto snapshot = ReadSnapshot(pid);
    if (auto* processes = std::get_if<std::vector<ProcessInfo>>(&snapshot)) {
        if (processes->empty()) {
            return Unavailable("The Windows process is no longer visible");
        }
        return std::move(processes->front());
    }
    return std::get<Error>(std::move(snapshot));
}

}  // namespace XOS::Platform::Internal
