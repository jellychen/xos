/**
 * @file timer-spec.h
 * @brief Timerfd syscall record.
 */

#ifndef MINIOS_ABI_TIMER_SPEC_H
#define MINIOS_ABI_TIMER_SPEC_H

#include "abi/time.h"

namespace XOS::MiniOS::Abi {

/**
 * @brief Native and compatibility AArch64 itimerspec layout.
 */
struct TimerSpec {
    /**
     * @brief Delay between expirations, zero for a single shot.
     */
    TimeValue interval_;

    /**
     * @brief First expiration time, zero disarms the timer.
     */
    TimeValue value_;
};

}  // namespace XOS::MiniOS::Abi

#endif
