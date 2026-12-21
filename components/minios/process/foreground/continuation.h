/**
 * @file continuation.h
 * @brief Trusted exception state for nested foreground signal handlers.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_CONTINUATION_H
#define MINIOS_PROCESS_FOREGROUND_CONTINUATION_H

#if defined(__arm__)
#include "arch/arm-common/foreground-frame.h"
#elif defined(__riscv)
#include "arch/riscv64/foreground-frame.h"
#elif defined(__mips__)
#include "arch/mips-common/foreground-frame.h"
#else
#include "arch/pc-common/foreground-frame.h"
#endif

namespace XOS::MiniOS::Detail {

/**
 * @brief Saved only while a callback is active. No privileged register is imported from userspace.
 */
struct ForegroundContinuation {
    /**
     * @brief Outer interrupted callback, or null at the original program boundary.
     */
    ForegroundContinuation* outer_;

    /**
     * @brief Blocked set before delivery or before an interrupted sigsuspend.
     */
    uint64_t mask_;

    /**
     * @brief Native context to resume, including the original system-call result.
     */
    uintptr_t frame_[ForegroundFrame::kWords];

    /**
     * @brief Reissue the interrupted blocking operation after handler return.
     */
    bool restart_;
};

}  // namespace XOS::MiniOS::Detail

#endif
