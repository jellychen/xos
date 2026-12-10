/**
 * @file audio-device-status.h
 * @brief Exposes the current lifecycle and error state of native audio output.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_STATUS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_STATUS_H

namespace XOS {

/**
 * @brief Snapshot of the output state. Native codes are specific to the active platform.
 */
struct AudioDeviceStatus {
    /**
     * @brief Progress of the most recently executed device operation.
     */
    enum class State {
        /**
         * @brief No native device is open.
         */
        CLOSED,

        /**
         * @brief The device thread is opening and configuring an output.
         */
        STARTING,

        /**
         * @brief The native output started successfully.
         */
        RUNNING,

        /**
         * @brief Playback is waiting for or attempting a bounded device restart.
         */
        RECOVERING,

        /**
         * @brief Opening failed or the platform reported a runtime output failure.
         */
        FAILED
    };

    /**
     * @brief Reason for the most recently observed output problem.
     */
    enum class Fault {
        /**
         * @brief No problem has been observed since the last explicit Start or Stop.
         */
        NONE,

        /**
         * @brief The backend reported a native playback error.
         */
        NATIVE,

        /**
         * @brief The opened device stopped requesting audio.
         */
        STALLED,

        /**
         * @brief The most recent device open failed.
         */
        OPEN_FAILED
    };

    /**
     * @brief Most recently observed state.
     */
    State state_{State::CLOSED};

    /**
     * @brief Most recent platform failure code, or zero when no native code was reported.
     */
    int native_error_{};

    /**
     * @brief Latest output problem in the current start and stop interval.
     */
    Fault fault_{Fault::NONE};

    /**
     * @brief Automatic reopen attempts and successes since the last explicit Start or Stop.
     */
    unsigned reopen_attempts_{};
    unsigned recoveries_{};
};

}  // namespace XOS

#endif
