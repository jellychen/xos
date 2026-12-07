/**
 * @file audio-remux-options.h
 * @brief Declares track, metadata, and cancellation settings for packet copying.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_REMUX_OPTIONS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_REMUX_OPTIONS_H

#include <net/core/stop-token.h>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace XOS {

/**
 * @brief Selects which audio tracks and container tags to copy without re-encoding.
 */
struct AudioRemuxOptions {
    /**
     * @brief Output container name, or empty to infer the format from the destination filename.
     */
    std::string format_;

    /**
     * @brief Absolute audio stream indexes in output order, or empty to copy all audio tracks.
     */
    std::vector<int> tracks_;

    /**
     * @brief Replacement container tags, or no value to preserve the original tags.
     */
    std::optional<std::map<std::string, std::string>> tags_;

    /**
     * @brief Cancellation checked between packets and before publishing the result.
     */
    Net::StopToken stop_;
};

}  // namespace XOS

#endif
