/**
 * @file me.h
 * @brief Queries and configures the calling process.
 * @details Windows and Foundation use UTF-8. Unix paths preserve native bytes.
 *          Returned data is owned by the caller. Coordinate global settings with other threads.
 */

#ifndef XOS_ME_ME_H
#define XOS_ME_ME_H

#include "cpu-sample.h"
#include "resource-limit.h"
#include "resource-usage.h"
#include "restrictions.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Me {

/**
 * @brief Owns the argument strings including the program name at index zero.
 */
using Arguments = std::vector<std::string>;

/**
 * @brief Lists zero-based logical CPU indices in the native affinity domain.
 */
using CpuSet = std::vector<unsigned>;

/**
 * @brief Names a C signal handler, including the SIG_DFL and SIG_IGN dispositions.
 */
using SignalHandler = void (*)(int);

/**
 * @brief Reads the live working directory. Coordinate concurrent changes externally.
 * @return Owned directory path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetWorkingDirectory();

/**
 * @brief Reads the current process ID.
 * @return Native process ID, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetProcessId() noexcept;

/**
 * @brief Reads the parent ID reported by the host.
 * @return Parent ID, possibly zero, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetParentProcessId() noexcept;

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName();

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath();

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments();

/**
 * @brief Identifies the effective user or Windows token user.
 * @return Owned decimal UID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetUserId();

/**
 * @brief Identifies the effective group or Windows token primary group.
 * @return Owned decimal GID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetGroupId();

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime();

/**
 * @brief Measures elapsed time since process creation using the reported wall clock.
 * @return Nonnegative elapsed duration, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetUptime();

/**
 * @brief Samples the current process without including child processes.
 * @return Best-effort counters collected successively, with unsupported fields empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] ResourceUsage GetResourceUsage();

/**
 * @brief Reads current resident memory independently of the lifetime peak.
 * @return Resident bytes, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::uint64_t> GetMemoryUsage();

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept;

/**
 * @brief Captures a baseline or end point for an explicit CPU interval.
 * @return A sample for GetCpuUsage(), or nullopt if unavailable.
 */
[[nodiscard]] std::optional<CpuSample> GetCpuSample() noexcept;

/**
 * @brief Calculates CPU load with one fully occupied logical CPU equal to 100%.
 * @param previous Earlier reading borrowed for this calculation.
 * @param current Later reading from the same process.
 * @return Percentage, possibly over 100, or nullopt for inconsistent samples.
 */
[[nodiscard]] std::optional<double> GetCpuUsage(
    const CpuSample& previous,
    const CpuSample& current) noexcept;

/**
 * @brief Samples process load since the previous call on this thread without sleeping.
 * @return Percent per logical CPU, or nullopt on first call, failure or invalid interval.
 * @details Call periodically from the same thread. For independent consumers use GetCpuSample().
 * @code
 * auto start = XOS::Me::GetCpuSample();
 * RunWorkload();
 * auto end = XOS::Me::GetCpuSample();
 * if (start && end) {
 *     auto percent = XOS::Me::GetCpuUsage(*start, *end);
 * }
 * @endcode
 */
[[nodiscard]] std::optional<double> GetCpuUsage() noexcept;

/**
 * @brief Reads the native nice value or Windows priority class.
 * @return Native scheduling priority, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<int> GetPriority() noexcept;

/**
 * @brief Reads the process affinity mask. Linux addresses the thread group leader.
 * @return Owned CPU indices, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<CpuSet> GetCpuAffinity();

/**
 * @brief Counts eligible CPUs, falling back to active CPUs when affinity is unknown.
 * @return Logical CPU count, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<unsigned> GetAvailableCpuCount();

/**
 * @brief Reads the process limits for one resource.
 * @param resource Resource and units to query.
 * @return Soft and hard bounds, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<ResourceLimit> GetResourceLimit(Resource resource) noexcept;

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions();

/**
 * @brief Changes the working directory shared by all threads.
 * @param path Borrowed nonempty directory path without embedded NUL.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetWorkingDirectory(std::string_view path);

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name);

/**
 * @brief Requests a new priority, subject to scheduler permissions.
 * @param priority Native nice value or Windows priority class.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetPriority(int priority) noexcept;

/**
 * @brief Requests CPU affinity for the process or Linux thread group leader.
 * @param cpus Borrowed nonempty list of logical CPU indices.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetCpuAffinity(std::span<const unsigned> cpus) noexcept;

/**
 * @brief Updates only the soft bound. Serialize concurrent limit changes externally.
 * @param resource Resource whose soft bound should change.
 * @param value New bound in native resource units, nullopt for unlimited.
 * @return True on success, false for unsupported, invalid or denied requests.
 */
[[nodiscard]] bool SetSoftResourceLimit(
    Resource                     resource,
    std::optional<std::uint64_t> value) noexcept;

/**
 * @brief Changes the process file creation mask. Coordinate all file creation externally.
 * @param mask Permission bits to clear, in the range 0000 through 0777.
 * @return Previous mask for restoration, or nullopt on failure or unsupported hosts.
 */
[[nodiscard]] std::optional<unsigned> SetFileCreationMask(unsigned mask) noexcept;

/**
 * @brief Installs a process-wide C signal disposition until replaced or reset by the runtime.
 * @param signalNumber Catchable signal supported by the runtime.
 * @param handler SIG_DFL, SIG_IGN or a signal-safe function valid while installed.
 * @return Previous disposition, or nullopt if the runtime rejects the request.
 */
[[nodiscard]] std::optional<SignalHandler> SetSignalHandler(
    int           signalNumber,
    SignalHandler handler) noexcept;

}  // namespace XOS::Me

#endif  // XOS_ME_ME_H
