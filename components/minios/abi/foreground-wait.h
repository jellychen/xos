/**
 * @file foreground-wait.h
 * @brief Additional arguments for a timed private word wait on three-register targets.
 */

#ifndef MINIOS_ABI_FOREGROUND_WAIT_H
#define MINIOS_ABI_FOREGROUND_WAIT_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Absolute clock deadline and the expected value copied before blocking.
 */
struct ForegroundWait {
    /**
     * @brief Whole seconds on the selected clock.
     */
    long seconds_;

    /**
     * @brief Nanosecond fraction of the target second.
     */
    long nanoseconds_;

    /**
     * @brief Word value that must still match at registration.
     */
    uint32_t expected_;
};

}  // namespace XOS::MiniOS::Abi

#endif  // MINIOS_ABI_FOREGROUND_WAIT_H
