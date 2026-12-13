/**
 * @file time.h
 * @brief Shared clock IDs and fixed-width EL0 time values.
 */

#ifndef MINIOS_ABI_TIME_H
#define MINIOS_ABI_TIME_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/*
 * Clock IDs and sleep flags follow the Arm64 POSIX runtime.
 */
constexpr int      kClockRealtime        = 0;
constexpr int      kClockMonotonic       = 1;
constexpr int      kClockBoottime        = 7;
constexpr unsigned kTimerAbsolute        = 1;
constexpr uint64_t kNanosecondsPerSecond = 1000000000;

/**
 * @brief Fixed-width representation of the public Arm64 timespec.
 */
struct TimeValue {
    /**
     * @brief Whole seconds.
     */
    int64_t seconds_;

    /**
     * @brief Fraction of a second in nanoseconds.
     */
    int64_t nanoseconds_;
};

}  // namespace XOS::MiniOS::Abi

#endif
