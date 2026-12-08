/**
 * @file audio-device-recovery-policy.h
 * @brief Default timing for detecting and recovering lost audio hardware.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_RECOVERY_POLICY_H
#define NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_RECOVERY_POLICY_H

#include <chrono>

namespace XOS::Detail {

/**
 * @brief Controls stall detection and the retry budget on the device control thread.
 */
struct AudioDeviceRecoveryPolicy {
    /**
     * @brief Poll interval while an output is active or awaiting a retry.
     */
    std::chrono::milliseconds poll_interval_{100};

    /**
     * @brief Time without a nonempty native submission before treating the output as stalled.
     */
    std::chrono::milliseconds stall_timeout_{3000};

    /**
     * @brief Delay before the first reopen, doubling for each consecutive attempt.
     */
    std::chrono::milliseconds retry_delay_{250};

    /**
     * @brief Time with steady device submissions before resetting the consecutive retry budget.
     */
    std::chrono::milliseconds healthy_interval_{10000};

    /**
     * @brief Maximum automatic reopens per fault episode.
     */
    unsigned max_attempts_{3};
};

}  // namespace XOS::Detail

#endif
