/**
 * @file process-inspection.cc
 * @brief Reads Linux process identities and resource snapshots from procfs.
 */

#include "procfs.h"
#include "../process-inspection.h"
#include "../detail/result.h"

#include "common/functional/scope-exit.h"

#include <array>
#include <charconv>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <string_view>
#include <unistd.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Read an unsigned decimal field without depending on the process locale.
 * @param text Native field.
 * @return Parsed value or an empty optional.
 */
std::optional<std::uint64_t> Number(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    std::uint64_t value  = 0;
    const auto    result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size()
               ? std::optional(value)
               : std::nullopt;
}

/**
 * @brief Read a bounded procfs file relative to a pinned process directory.
 * @param directory Open procfs PID directory.
 * @param file Null-terminated file name in that directory.
 * @return Owned text or a native read error.
 */
Result<std::string> ReadFile(int directory, const char* file) {
    const auto descriptor = openat(directory, file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) {
        return Result<std::string>::Failure(ErrnoError());
    }
    const XOS::Common::ScopeExit closeFile([&]() noexcept { close(descriptor); });
    std::string                  text;
    std::array<char, 4096>       buffer;
    while (text.size() < 128 * 1024) {
        const auto size = read(descriptor, buffer.data(), buffer.size());
        if (size == 0) {
            return Result<std::string>::Success(std::move(text));
        }
        if (size < 0) {
            if (errno == EINTR) {
                continue;
            }
            return Result<std::string>::Failure(ErrnoError());
        }
        text.append(buffer.data(), static_cast<std::size_t>(size));
    }
    return Result<std::string>::Failure(std::make_error_code(std::errc::value_too_large));
}

/**
 * @brief Verify that numeric procfs entries use the same PID namespace as getpid and kill.
 * @return Success for the current PID namespace, unsupported for an absent or foreign procfs,
 *         or the native error that prevented access.
 */
Result<void> CheckProcPidView() {
    std::array<char, 32> link;
    const auto           size = readlink("/proc/self", link.data(), link.size());
    if (size < 0) {
        return errno == ENOENT || errno == ENOTDIR || errno == EINVAL
                   ? Unsupported<void>()
                   : Result<void>::Failure(ErrnoError());
    }
    const auto pid = static_cast<std::uint64_t>(getpid());
    if (static_cast<std::size_t>(size) >= link.size() ||
        Number(std::string_view(link.data(), static_cast<std::size_t>(size))) != pid) {
        return Unsupported<void>();
    }

    // Equal numeric IDs are possible in different namespaces. NSpid includes one column per
    // nested namespace, starting with the namespace that mounted procfs.
    const auto directory = open("/proc/self", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) {
        return errno == ENOENT ? Unsupported<void>() : Result<void>::Failure(ErrnoError());
    }
    const XOS::Common::ScopeExit closeDirectory([&]() noexcept { close(directory); });
    const auto                   status = ReadFile(directory, "status");
    if (!status) {
        return status.GetError() == std::errc::no_such_file_or_directory
                   ? Unsupported<void>()
                   : Result<void>::Failure(status.GetError());
    }
    const auto contents = std::string_view(status.GetValue());
    const auto entry    = contents.find("\nNSpid:");
    if (entry != contents.npos) {
        auto ids         = contents.substr(entry + sizeof("\nNSpid:") - 1);
        ids              = ids.substr(0, ids.find('\n'));
        const auto first = NextProcField(ids);
        if (Number(first) != pid || !NextProcField(ids).empty()) {
            return Unsupported<void>();
        }
    }
    return Result<void>::Success();
}

/**
 * @brief Convert a native process scheduler clock count.
 * @param ticks Unsigned kernel ticks.
 * @return Nanoseconds when the clock frequency and result are representable.
 */
std::optional<std::chrono::nanoseconds> TickDuration(std::optional<std::uint64_t> ticks) {
    static const auto rate = sysconf(_SC_CLK_TCK);
    if (!ticks || rate <= 0) {
        return std::nullopt;
    }
    /*
     * Split before scaling so 32-bit Android never rounds large counters through double.
     */
    constexpr std::uint64_t kScale = 1'000'000'000;
    constexpr std::uint64_t kMax   = std::chrono::nanoseconds::max().count();
    const auto              hz     = static_cast<std::uint64_t>(rate);
    const auto              whole  = *ticks / hz;
    const auto              part   = *ticks % hz;
    if (whole > kMax / kScale || part > UINT64_MAX / kScale) {
        return std::nullopt;
    }
    const auto value = whole * kScale + part * kScale / hz;
    if (value > kMax) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(value);
}

/**
 * @brief Determine the current boot epoch for process start timestamps.
 * @return Integral Unix seconds or an empty optional.
 */
std::optional<std::chrono::seconds> BootTime() {
    std::ifstream file("/proc/stat");
    std::string   line;
    while (std::getline(file, line)) {
        if (std::string_view(line).starts_with("btime ")) {
            const auto epoch = Number(std::string_view(line).substr(6));
            if (epoch && *epoch < 8'000'000'000) {
                return std::chrono::seconds(*epoch);
            }
            break;
        }
    }
    return std::nullopt;
}

/**
 * @brief Parse the stable fields of /proc/PID/stat, including names with parentheses.
 * @param stat Owned by the caller for the lifetime of these reads.
 * @param details Whether to fill cumulative CPU, time and memory fields.
 * @param info Process snapshot to populate.
 * @return True when the record contained all required positions.
 */
bool ReadStat(std::string_view stat, bool details, ProcessInfo& info) {
    const auto begin = stat.find('(');
    const auto end   = stat.rfind(')');
    if (begin == stat.npos || end == stat.npos || end <= begin || end + 1 == stat.size()) {
        return false;
    }
    info.name_                              = stat.substr(begin + 1, end - begin - 1);
    auto                             fields = stat.substr(end + 1);
    std::array<std::string_view, 22> values;
    for (auto& field : values) {
        field = NextProcField(fields);
        if (field.empty()) {
            return false;
        }
    }
    const auto number = [&](std::size_t field) { return Number(values[field - 3]); };
    info.state_       = values[0];
    if (const auto parent = number(4); parent && *parent <= std::numeric_limits<int>::max()) {
        info.parent_pid_ = static_cast<std::int64_t>(*parent);
    }
    info.thread_count_ = number(20);
    if (!details) {
        return true;
    }

    info.user_cpu_time_     = TickDuration(number(14));
    info.system_cpu_time_   = TickDuration(number(15));
    info.minor_page_faults_ = number(10);
    info.major_page_faults_ = number(12);
    if (info.minor_page_faults_ && info.major_page_faults_ &&
        *info.minor_page_faults_ <= UINT64_MAX - *info.major_page_faults_) {
        info.page_faults_ = *info.minor_page_faults_ + *info.major_page_faults_;
    }
    if (const auto start = TickDuration(number(22)); start && *start < std::chrono::years(20)) {
        if (const auto boot = BootTime()) {
            info.started_at_ = std::chrono::system_clock::time_point(
                std::chrono::duration_cast<std::chrono::system_clock::duration>(*boot + *start));
        }
    }
    info.virtual_memory_bytes_ = number(23);
    static const auto page     = sysconf(_SC_PAGESIZE);
    if (const auto rss = number(24); rss && page > 0 && *rss <= UINT64_MAX / page) {
        info.resident_memory_bytes_ = *rss * page;
    }
    return true;
}

/**
 * @brief Parse available read-only resource fields from a procfs key/value file.
 * @param contents Contents of status or io.
 * @param info Record to enrich.
 */
void ReadCounters(std::string_view contents, ProcessInfo& info) {
    using Field = std::optional<std::uint64_t>                  ProcessInfo::*;
    constexpr std::array<std::pair<std::string_view, Field>, 8> kCounters{
        {
         {"Uid", &ProcessInfo::user_id_},
         {"Gid", &ProcessInfo::group_id_},
         {"read_bytes", &ProcessInfo::read_bytes_},
         {"write_bytes", &ProcessInfo::written_bytes_},
         {"syscr", &ProcessInfo::read_operations_},
         {"syscw", &ProcessInfo::write_operations_},
         {"voluntary_ctxt_switches", &ProcessInfo::voluntary_context_switches_},
         {"nonvoluntary_ctxt_switches", &ProcessInfo::involuntary_context_switches_},
         }
    };
    constexpr std::array<std::pair<std::string_view, Field>, 6> kMemory{
        {
         {"VmRSS", &ProcessInfo::resident_memory_bytes_},
         {"VmHWM", &ProcessInfo::peak_resident_memory_bytes_},
         {"VmSize", &ProcessInfo::virtual_memory_bytes_},
         {"VmPeak", &ProcessInfo::peak_virtual_memory_bytes_},
         {"VmSwap", &ProcessInfo::swap_bytes_},
         {"RssShmem", &ProcessInfo::shared_memory_bytes_},
         }
    };
    while (!contents.empty()) {
        const auto end  = contents.find('\n');
        auto       line = contents.substr(0, end);
        contents.remove_prefix(end == contents.npos ? contents.size() : end + 1);
        const auto delimiter = line.find(':');
        if (delimiter == line.npos) {
            continue;
        }
        const auto key = line.substr(0, delimiter);
        line.remove_prefix(delimiter + 1);
        if (const auto value = Number(NextProcField(line))) {
            for (const auto& [name, member] : kCounters) {
                if (key == name) {
                    info.*member = *value;
                    break;
                }
            }
            if (NextProcField(line) == "kB" && *value <= UINT64_MAX / 1024) {
                for (const auto& [name, member] : kMemory) {
                    if (key == name) {
                        info.*member = *value * 1024;
                        break;
                    }
                }
            }
        }
    }
}

/**
 * @brief Count descriptors when the kernel exposes the process fd directory.
 * @param directory Pinned process directory descriptor.
 * @param self Whether the query itself owns two of the enumerated descriptors.
 * @return A descriptor snapshot or an empty optional.
 */
std::optional<std::uint64_t> CountDescriptors(int directory, bool self) {
    const auto descriptor = openat(directory, "fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (descriptor < 0) {
        return std::nullopt;
    }
    auto* entries = fdopendir(descriptor);
    if (!entries) {
        close(descriptor);
        return std::nullopt;
    }
    const XOS::Common::ScopeExit closeEntries([&]() noexcept { closedir(entries); });
    std::uint64_t                count = 0;
    for (;;) {
        errno             = 0;
        const auto* entry = readdir(entries);
        if (!entry) {
            return errno == 0 ? std::optional(self && count >= 2 ? count - 2 : count)
                              : std::nullopt;
        }
        if (entry->d_name[0] != '.') {
            ++count;
        }
    }
}

/**
 * @brief Read metadata through one opened PID directory to keep reads on the same identity.
 * @param pid Process ID visible to the caller.
 * @param details Whether to collect the full set of resource information.
 * @return A native process snapshot or the error preventing its identity from being read.
 */
Result<ProcessInfo> ReadProcess(std::int64_t pid, bool details) {
    const auto path      = "/proc/" + std::to_string(pid);
    const auto directory = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) {
        return Result<ProcessInfo>::Failure(ErrnoError());
    }
    const XOS::Common::ScopeExit closeDirectory([&]() noexcept { close(directory); });
    const auto                   stat = ReadFile(directory, "stat");
    if (!stat) {
        return Result<ProcessInfo>::Failure(stat.GetError());
    }
    ProcessInfo info;
    info.pid_ = pid;
    if (!ReadStat(stat.GetValue(), details, info)) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::io_error));
    }
    if (details) {
        std::array<char, 4096> pathBuffer;
        const auto length = readlinkat(directory, "exe", pathBuffer.data(), pathBuffer.size());
        if (length > 0 && static_cast<std::size_t>(length) < pathBuffer.size()) {
            info.executable_.emplace(pathBuffer.data(), static_cast<std::size_t>(length));
        }
        for (const auto* file : {"status", "io"}) {
            if (const auto counters = ReadFile(directory, file)) {
                ReadCounters(counters.GetValue(), info);
            }
        }
        info.descriptor_count_ = CountDescriptors(directory, pid == getpid());
    }
    return Result<ProcessInfo>::Success(std::move(info));
}

}  // namespace

/**
 * @brief Enumerate visible process identifiers without collecting resource data.
 * @return The PID snapshot or a procfs access error.
 */
Result<std::vector<std::int64_t>> ListProcPids() {
    if (const auto view = CheckProcPidView(); !view) {
        return Result<std::vector<std::int64_t>>::Failure(view.GetError());
    }
    auto* directory = opendir("/proc");
    if (!directory) {
        return Result<std::vector<std::int64_t>>::Failure(
            errno == ENOENT ? std::make_error_code(std::errc::operation_not_supported)
                            : ErrnoError());
    }
    const XOS::Common::ScopeExit closeDirectory([&]() noexcept { closedir(directory); });
    std::vector<std::int64_t>    pids;
    for (;;) {
        errno             = 0;
        const auto* entry = readdir(directory);
        if (!entry) {
            return errno == 0 ? Result<std::vector<std::int64_t>>::Success(std::move(pids))
                              : Result<std::vector<std::int64_t>>::Failure(ErrnoError());
        }
        if (const auto pid = Number(entry->d_name); pid && *pid && *pid <= INT32_MAX) {
            pids.push_back(static_cast<std::int64_t>(*pid));
        }
    }
}

/**
 * @brief Collect lightweight process identities as accessible to the caller.
 * @return Visible processes, retaining PID-only entries for unreadable records.
 */
Result<std::vector<ProcessInfo>> ReadProcesses() {
    const auto pids = ListProcPids();
    if (!pids) {
        return Result<std::vector<ProcessInfo>>::Failure(pids.GetError());
    }
    std::vector<ProcessInfo> processes;
    processes.reserve(pids.GetValue().size());
    for (const auto pid : pids.GetValue()) {
        auto info = ReadProcess(pid, false);
        if (info) {
            processes.push_back(std::move(info).GetValue());
        } else if (
            info.GetError() != std::errc::no_such_file_or_directory &&
            info.GetError() != std::errc::no_such_process) {
            ProcessInfo protectedProcess;
            protectedProcess.pid_ = pid;
            processes.push_back(std::move(protectedProcess));
        }
    }
    return Result<std::vector<ProcessInfo>>::Success(std::move(processes));
}

/**
 * @brief Read one Linux identity and accessible resource fields.
 * @param pid Validated positive process ID.
 * @param details Whether to include resource information.
 * @return Data or a native error.
 */
Result<ProcessInfo> ReadProcessInfo(std::int64_t pid, bool details) {
    if (const auto view = CheckProcPidView(); !view) {
        return Result<ProcessInfo>::Failure(view.GetError());
    }
    auto info = ReadProcess(pid, details);
    if (!info && info.GetError() == std::errc::no_such_file_or_directory) {
        return Result<ProcessInfo>::Failure(std::make_error_code(std::errc::no_such_process));
    }
    return info;
}

}  // namespace XOS::OS::Detail
