/**
 * @file cpu-sample.h
 * @brief Pairs process CPU time with a monotonic timestamp.
 */

#ifndef XOS_ME_CPU_SAMPLE_H
#define XOS_ME_CPU_SAMPLE_H

#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::Me {

/**
 * @brief Stores one reading from GetCpuSample() for an independent sampling interval.
 */
struct CpuSample {
    /**
     * @brief Monotonic wall time at collection.
     */
    std::chrono::steady_clock::time_point timestamp_{};

    /**
     * @brief Accumulated user and kernel CPU time.
     */
    std::chrono::nanoseconds cpu_time_{};

    /**
     * @brief Process ID when available, used to reject inherited samples after fork.
     */
    std::optional<std::uint64_t> process_id_;
};

}  // namespace XOS::Me

#endif  // XOS_ME_CPU_SAMPLE_H
