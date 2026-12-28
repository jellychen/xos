/**
 * @file me.cc
 * @brief Combines independent process observations into elapsed time and CPU percentages.
 */

#include "me.h"
#include "native.h"

#if !defined(__wasi__)
#include <csignal>
#endif
#include <utility>

#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
#include <thread>
#endif

namespace XOS::Me {

/**
 * @brief Measures elapsed time since process creation using the reported wall clock.
 * @return Nonnegative elapsed duration, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetUptime() {
    /*
     * A wall clock adjustment can place creation in the future.
     */
    const auto start = GetStartTime();
    const auto now   = std::chrono::system_clock::now();
    if (!start || now < *start) {
        return std::nullopt;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now - *start);
}

/**
 * @brief Reads current resident memory independently of the lifetime peak.
 * @return Resident bytes, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::uint64_t> GetMemoryUsage() {
    /*
     * Avoid walking the descriptor or thread tables for a memory-only query.
     */
    ResourceUsage usage;
    Detail::ReadMemory(usage);
    return usage.resident_memory_bytes_;
}

/**
 * @brief Captures a baseline or end point for an explicit CPU interval.
 * @return A sample for GetCpuUsage(), or nullopt if unavailable.
 */
[[nodiscard]] std::optional<CpuSample> GetCpuSample() noexcept {
    /*
     * A failed CPU clock read cannot establish a baseline.
     */
    const auto elapsed = GetCpuTime();
    if (!elapsed) {
        return std::nullopt;
    }
    return CpuSample{std::chrono::steady_clock::now(), *elapsed, GetProcessId()};
}

/**
 * @brief Calculates CPU load with one fully occupied logical CPU equal to 100%.
 * @param previous Earlier reading borrowed for this calculation.
 * @param current Later reading from the same process.
 * @return Percentage, possibly over 100, or nullopt for inconsistent samples.
 */
[[nodiscard]] std::optional<double> GetCpuUsage(
    const CpuSample& previous,
    const CpuSample& current) noexcept {
    /*
     * Reject clock regressions, a zero interval and samples spanning a fork.
     */
    if (current.process_id_ != previous.process_id_ || current.timestamp_ <= previous.timestamp_ ||
        previous.cpu_time_.count() < 0 || current.cpu_time_ < previous.cpu_time_) {
        return std::nullopt;
    }

    /*
     * Compute differences before conversion to preserve short intervals.
     * Multiple threads may accumulate more CPU time than elapsed wall time.
     */
    const std::chrono::duration<double> cpu  = current.cpu_time_ - previous.cpu_time_;
    const std::chrono::duration<double> wall = current.timestamp_ - previous.timestamp_;
    return 100.0 * cpu.count() / wall.count();
}

/**
 * @brief Samples process load since the previous call on this thread without sleeping.
 * @return Percent per logical CPU, or nullopt on first call, failure or invalid interval.
 */
[[nodiscard]] std::optional<double> GetCpuUsage() noexcept {
    /*
     * Each polling thread owns its baseline. A missing sample breaks the interval.
     */
    thread_local std::optional<CpuSample> baseline;
    const auto                            previous = std::exchange(baseline, GetCpuSample());
    return previous && baseline ? GetCpuUsage(*previous, *baseline) : std::nullopt;
}

/**
 * @brief Counts eligible CPUs, falling back to active CPUs when affinity is unknown.
 * @return Logical CPU count, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<unsigned> GetAvailableCpuCount() {
    /*
     * An explicit CPU mask is more precise than a machine-wide concurrency hint.
     */
    if (const auto affinity = GetCpuAffinity()) {
        return static_cast<unsigned>(affinity->size());
    }
#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    /*
     * Zero means that the runtime has no hardware concurrency estimate.
     */
    if (const auto count = std::thread::hardware_concurrency()) {
        return count;
    }
#endif
    return std::nullopt;
}

/**
 * @brief Installs a process-wide C signal disposition until replaced or reset by the runtime.
 * @param signalNumber Catchable signal supported by the runtime.
 * @param handler SIG_DFL, SIG_IGN or a signal-safe function valid while installed.
 * @return Previous disposition, or nullopt if the runtime rejects the request.
 */
[[nodiscard]] std::optional<SignalHandler> SetSignalHandler(
    int           signalNumber,
    SignalHandler handler) noexcept {
#if defined(__wasi__)
    /*
     * WASI does not provide process signal dispositions.
     */
    (void)signalNumber;
    (void)handler;
    return std::nullopt;
#else
    /*
     * Reject invalid sentinels before entering the C runtime. The Windows CRT
     * invokes its invalid parameter handler for unsupported signal numbers.
     */
    if (signalNumber <= 0 || handler == SIG_ERR) {
        return std::nullopt;
    }
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (signalNumber != SIGABRT && signalNumber != SIGFPE && signalNumber != SIGILL &&
        signalNumber != SIGINT && signalNumber != SIGSEGV && signalNumber != SIGTERM &&
        signalNumber != SIGBREAK) {
        return std::nullopt;
    }
#endif

    /*
     * SIG_DFL may be a null pointer and must remain an engaged optional.
     */
    const auto previous = std::signal(signalNumber, handler);
    if (previous == SIG_ERR) {
        return std::nullopt;
    }
    return previous;
#endif
}

}  // namespace XOS::Me
