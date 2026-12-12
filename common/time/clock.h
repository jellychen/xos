/**
 * @file clock.h
 * @brief Reads the system wall clock and Unix timestamps.
 */

#ifndef COMMON_TIME_CLOCK_H
#define COMMON_TIME_CLOCK_H

#ifndef COMMON_PORTABLE
#include <absl/time/clock.h>
#include <absl/time/time.h>
#endif

#include <chrono>
#include <cstdint>

namespace XOS::Common {

/**
 * @brief System clock instant expressed in milliseconds since the Unix epoch.
 */
using SystemTime = std::chrono::sys_time<std::chrono::milliseconds>;

/**
 * @brief Read the current wall clock at millisecond resolution.
 * @return System clock instant. Clock corrections can move this time backwards.
 */
[[nodiscard]] inline SystemTime GetSystemTime() noexcept {
#ifdef COMMON_PORTABLE
    return std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
#else
    return SystemTime(std::chrono::milliseconds(absl::ToUnixMillis(absl::Now())));
#endif
}

/**
 * @brief Read the current Unix timestamp in whole seconds.
 * @return Seconds since 1970-01-01T00:00:00Z, rounded down.
 */
[[nodiscard]] inline std::int64_t GetUnixTimestamp() noexcept {
    return std::chrono::floor<std::chrono::seconds>(GetSystemTime()).time_since_epoch().count();
}

/**
 * @brief Read the current Unix timestamp with millisecond resolution.
 * @return Milliseconds since 1970-01-01T00:00:00Z.
 */
[[nodiscard]] inline std::int64_t GetUnixTimestampMilliseconds() noexcept {
    return GetSystemTime().time_since_epoch().count();
}

}  // namespace XOS::Common

#endif  // COMMON_TIME_CLOCK_H
