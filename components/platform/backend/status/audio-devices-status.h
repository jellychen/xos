/**
 * @file audio-devices-status.h
 * @brief Captures the reported headphone and microphone endpoints.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICES_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICES_STATUS_H

#include "audio-device.h"

#include <vector>

namespace XOS::Platform {

/**
 * @brief Describes the endpoints visible to the native audio provider.
 */
struct AudioDevicesStatus {
    /**
     * @brief Visible endpoints and their last reported connection and route states.
     */
    std::vector<AudioDevice> devices_;
    /**
     * @brief True when the provider can only inspect routes available to the application.
     */
    bool application_scope_ = false;

    /**
     * @brief Compares inventories for subscription change detection.
     * @return True when the scope and reported endpoints match.
     */
    bool operator==(const AudioDevicesStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICES_STATUS_H
