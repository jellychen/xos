/**
 * @file audio-status.h
 * @brief Volume and mute state for the selected default audio output.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_AUDIO_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_AUDIO_STATUS_H

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Volume and mute state for the selected default audio output.
 */
struct AudioStatus {
    /**
     * @brief Volume as a percentage from 0 to 100.
     */
    std::optional<int> volume_percent_;
    /**
     * @brief Whether the output is muted, if reported.
     */
    std::optional<bool> muted_;
    /**
     * @brief Identity of the observed output.
     */
    std::optional<std::string> output_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const AudioStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_AUDIO_STATUS_H
