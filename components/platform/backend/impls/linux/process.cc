/**
 * @file process.cc
 * @brief Reads visible Linux processes and resource counters from procfs.
 */

#include "../../backend-internal.h"
#include "../../process-native.h"
#include "../generic/proc-fields.h"
#include "common/functional/scope-exit.h"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <charconv>
#include <fstream>
#include <limits>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Converts Linux clock ticks to a bounded portable duration.
 * @param ticks Nonnegative count from procfs.
 * @param rate Number of clock ticks per second.
 * @return Duration when representable, or an empty value.
 */
std::optional<std::chrono::nanoseconds> TickDuration(std::uint64_t ticks, long rate) {
    if (rate <= 0) {
        return std::nullopt;
    }
    const long double nanos = static_cast<long double>(ticks) * 1'000'000'000 / rate;
    if (nanos >= std::numeric_limits<std::int64_t>::max()) {
        return std::nullopt;
    }
    return std::chrono::nanoseconds(static_cast<std::int64_t>(nanos));
}

/**
 * @brief Reads the boot time once for a batch of procfs process records.
 * @return Wall time at boot or an empty value if unavailable.
 */
std::optional<std::chrono::seconds> BootTime() {
    std::ifstream stat("/proc/stat");
    std::string   line;
    while (std::getline(stat, line)) {
        if (line.starts_with("btime ")) {
            std::int64_t epoch = 0;
            const auto parsed  = std::from_chars(line.data() + 6, line.data() + line.size(), epoch);
            if (parsed.ec == std::errc{} && parsed.ptr == line.data() + line.size() && epoch >= 0 &&
                epoch < 9'000'000'000) {
                return std::chrono::seconds(epoch);
            }
            break;
        }
    }
    return std::nullopt;
}

/**
 * @brief Reads a process record using one procfs directory descriptor to pin its identity.
 * @param procDirectory Borrowed descriptor for the procfs root.
 * @param pid Native PID used as a procfs directory name.
 * @param boot Wall-clock boot time for converting process start ticks.
 * @param ticks Kernel clock ticks per second.
 * @param page Bytes in one memory page.
 * @return Process identity and any readable details, or a native process error.
 */
Result<ProcessInfo> ReadProcess(
    int                                 procDirectory,
    std::uint32_t                       pid,
    std::optional<std::chrono::seconds> boot,
    long                                ticks,
    long                                page) {
    // Any decimal uint32_t and its terminator fit without allocating a path for each PID.
    std::array<char, std::numeric_limits<std::uint32_t>::digits10 + 2> nameBuffer{};
    (void)std::to_chars(nameBuffer.data(), nameBuffer.data() + nameBuffer.size() - 1, pid);
    const int directory =
        openat(procDirectory, nameBuffer.data(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory < 0) {
        return FileError({errno, std::generic_category()});
    }
    const XOS::Common::ScopeExit closeDirectory([&]() noexcept { close(directory); });
    const int stats = openat(directory, "stat", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (stats < 0) {
        return FileError({errno, std::generic_category()});
    }
    std::array<char, 4096> buffer;
    ssize_t                readSize;
    do {
        readSize = read(stats, buffer.data(), buffer.size());
    } while (readSize < 0 && errno == EINTR);
    const int statError = readSize < 0 ? errno : 0;
    close(stats);
    if (statError) {
        return FileError({statError, std::generic_category()});
    }
    if (readSize == 0 || static_cast<std::size_t>(readSize) == buffer.size()) {
        return Unavailable("Could not read complete procfs process metadata");
    }
    const std::string_view stat(buffer.data(), static_cast<std::size_t>(readSize));
    const auto             first = stat.find('(');
    const auto             last  = stat.rfind(')');
    if (first == std::string_view::npos || last == std::string_view::npos || last <= first ||
        last + 2 >= stat.size()) {
        return Unavailable("The procfs process record is malformed");
    }
    ProcessInfo info;
    info.pid_       = pid;
    const auto name = stat.substr(first + 1, last - first - 1);
    if (ValidNativeText(name)) {
        info.name_ = name;
    }

    // comm may contain spaces and closing parentheses. Its final delimiter precedes field 3.
    auto                             fields = stat.substr(last + 2);
    std::array<std::string_view, 22> values;
    for (auto& field : values) {
        field = NextProcField(fields);
        if (field.empty()) {
            return Unavailable("The procfs process statistics are incomplete");
        }
    }
    const auto number = [&](std::size_t field) -> std::optional<std::uint64_t> {
        const auto&   text   = values[field - 3];
        std::uint64_t value  = 0;
        const auto    parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size()
                   ? std::optional<std::uint64_t>(value)
                   : std::nullopt;
    };
    if (const auto parent = number(4); parent && *parent <= UINT32_MAX) {
        info.parent_pid_ = static_cast<std::uint32_t>(*parent);
    }
    if (const auto user = number(14)) {
        info.user_cpu_time_ = TickDuration(*user, ticks);
    }
    if (const auto system = number(15)) {
        info.system_cpu_time_ = TickDuration(*system, ticks);
    }
    if (const auto threads = number(20); threads && *threads <= UINT32_MAX) {
        info.thread_count_ = static_cast<std::uint32_t>(*threads);
    }
    if (const auto start = number(22); boot && start && ticks > 0 && *start / ticks < 100'000'000) {
        if (const auto elapsed = TickDuration(*start, ticks)) {
            info.started_at_ = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                std::chrono::system_clock::time_point(*boot) + *elapsed);
        }
    }
    if (const auto resident = number(24); resident && page > 0 && *resident <= UINT64_MAX / page) {
        info.resident_memory_bytes_ = *resident * page;
    }
    const auto length = readlinkat(directory, "exe", buffer.data(), buffer.size());
    if (length > 0 && static_cast<std::size_t>(length) < buffer.size() && buffer.front() == '/') {
        info.executable_ = std::string_view(buffer.data(), static_cast<std::size_t>(length));
    }
    const int status = openat(directory, "status", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (status >= 0) {
        ssize_t count;
        do {
            count = read(status, buffer.data(), buffer.size());
        } while (count < 0 && errno == EINTR);
        close(status);
        if (count > 0) {
            const std::string_view contents(buffer.data(), static_cast<std::size_t>(count));
            const auto             uid = contents.find("\nUid:\t");
            if (uid != std::string_view::npos) {
                std::uint32_t realUid = 0;
                const auto    id      = std::from_chars(
                    contents.data() + uid + 6, contents.data() + contents.size(), realUid);
                if (id.ec == std::errc{}) {
                    info.user_id_ = realUid;
                }
            }
        }
    }
    return info;
}

}  // namespace

/**
 * @brief Checks whether Linux procfs is accessible in this namespace.
 * @return Current enumeration availability.
 */
Availability NativeProcessAvailability() {
    return access("/proc/self/stat", R_OK) == 0 ? Availability::AVAILABLE
                                                : Availability::UNAVAILABLE;
}

/**
 * @brief Reads a single process using procfs counters and descriptors.
 * @param pid Positive process identifier.
 * @return Process data or a native access error.
 */
Result<ProcessInfo> ReadNativeProcess(std::uint32_t pid) {
    if (pid > static_cast<std::uint32_t>(std::numeric_limits<pid_t>::max())) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "The process identifier is outside the Linux range"};
    }
    const int procDirectory = open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (procDirectory < 0) {
        return FileError({errno, std::generic_category()});
    }
    const XOS::Common::ScopeExit closeProc([&]() noexcept { close(procDirectory); });
    return ReadProcess(procDirectory, pid, BootTime(), sysconf(_SC_CLK_TCK), sysconf(_SC_PAGESIZE));
}

/**
 * @brief Enumerates visible numeric procfs directories.
 * @return Accessible records and PID-only entries for protected processes, or a directory error.
 */
Result<std::vector<ProcessInfo>> ReadNativeProcesses() {
    auto* const proc = opendir("/proc");
    if (!proc) {
        return FileError({errno, std::generic_category()});
    }
    const XOS::Common::ScopeExit closeProc([&]() noexcept { closedir(proc); });
    const int                    procDirectory = dirfd(proc);
    if (procDirectory < 0) {
        return FileError({errno, std::generic_category()});
    }
    std::vector<ProcessInfo> snapshot;
    const auto               boot  = BootTime();
    const auto               ticks = sysconf(_SC_CLK_TCK);
    const auto               page  = sysconf(_SC_PAGESIZE);
    for (;;) {
        // Other procfs reads can change errno. Only a failure from readdir invalidates the batch.
        errno             = 0;
        const auto* entry = readdir(proc);
        if (!entry) {
            if (errno) {
                return FileError({errno, std::generic_category()});
            }
            break;
        }
        const std::string_view name(entry->d_name);
        std::uint32_t          pid = 0;
        const auto parsed          = std::from_chars(name.data(), name.data() + name.size(), pid);
        if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || !pid) {
            continue;
        }
        auto details = ReadProcess(procDirectory, pid, boot, ticks, page);
        if (auto* info = std::get_if<ProcessInfo>(&details)) {
            snapshot.push_back(std::move(*info));
            continue;
        }
        auto& error = std::get<Error>(details);
        if (error.code_ == ErrorCode::PERMISSION_DENIED) {
            ProcessInfo protectedProcess;
            protectedProcess.pid_ = pid;
            snapshot.push_back(std::move(protectedProcess));
        } else if (error.code_ != ErrorCode::UNAVAILABLE) {
            // A process may exit during enumeration. A system-wide failure invalidates the batch.
            return std::move(error);
        }
    }
    return snapshot;
}

}  // namespace XOS::Platform::Internal
