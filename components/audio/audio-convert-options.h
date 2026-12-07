/**
 * @file audio-convert-options.h
 * @brief Declares bounded PCM conversion controls.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_CONVERT_OPTIONS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_CONVERT_OPTIONS_H

#include "audio-write-options.h"
#include <net/core/stop-token.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>

namespace XOS {

/**
 * @brief Controls a selected track's conversion, processing, and progress.
 */
struct AudioConvertOptions {
    /**
     * @brief Encoder and container settings.
     */
    AudioWriteOptions output_;

    /**
     * @brief Starting position in 48 kHz mixer frames, or no value to keep the reader's position.
     * @details An explicit position is counted from the start of decoded PCM for sample accuracy.
     */
    std::optional<std::size_t> first_frame_;

    /**
     * @brief Maximum number of input frames to convert, or no value to continue through EOF.
     */
    std::optional<std::size_t> frame_count_;

    /**
     * @brief Optional in-place processing for a borrowed block of normalized mixer PCM.
     */
    std::function<void(std::span<float>)> process_;

    /**
     * @brief Optional callback with the number of input frames sent to the writer so far.
     * @details Runs on the conversion thread. Completion of the future confirms publication.
     */
    std::function<void(std::size_t)> on_progress_;

    /**
     * @brief Signal checked between blocks and before publishing the output.
     */
    Net::StopToken stop_;
};

}  // namespace XOS

#endif
