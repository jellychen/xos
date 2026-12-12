/**
 * @file timer-spec.h
 * @brief Timerfd syscall record.
 */
#ifndef MINIOS_ABI_TIMER_SPEC_H
#define MINIOS_ABI_TIMER_SPEC_H

#include "abi/time.h"

namespace XOS::MiniOS::Abi {

/** @brief Native and compatibility AArch64 itimerspec layout. */
struct TimerSpec {
    TimeValue interval_;
    TimeValue value_;
};

}  // namespace XOS::MiniOS::Abi

#endif
