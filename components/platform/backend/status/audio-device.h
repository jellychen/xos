/**
 * @file audio-device.h
 * @brief Describes a headphone output or microphone input exposed by the system.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICE_H
#define NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICE_H

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Selects the direction and type of an audio endpoint.
 */
enum class AudioDeviceKind {
    /**
     * @brief Headphone or headset output.
     */
    HEADPHONES,
    /**
     * @brief Microphone or headset input, including built-in microphones.
     */
    MICROPHONE,
    /**
     * @brief Built-in or external speaker output, as identified by the audio provider.
     */
    SPEAKER
};

/**
 * @brief Reports connection and routing separately for one audio endpoint.
 */
struct AudioDevice {
    /**
     * @brief Opaque endpoint or connector identity within the current provider.
     */
    std::string id_;
    /**
     * @brief Endpoint role reported by the audio framework.
     */
    AudioDeviceKind kind_ = AudioDeviceKind::HEADPHONES;
    /**
     * @brief Reported presence or jack state. Empty when the driver cannot determine it.
     */
    std::optional<bool> connected_;
    /**
     * @brief Whether this endpoint is the selected default or current application route.
     */
    std::optional<bool> active_;
    /**
     * @brief Whether the endpoint is built in, when the provider can identify its origin.
     */
    std::optional<bool> built_in_;

    /**
     * @brief Compares the endpoint and its reported state.
     * @return True when all fields match.
     */
    bool operator==(const AudioDevice&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_AUDIO_DEVICE_H
