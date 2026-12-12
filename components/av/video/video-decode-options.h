/**
 * @file video-decode-options.h
 * @brief Selects video decoding policy and hardware backend.
 */

#ifndef XOS_AV_VIDEO_DECODE_OPTIONS_H
#define XOS_AV_VIDEO_DECODE_OPTIONS_H

#include "../async.h"

#include <optional>
#include <string>

namespace XOS::AV {

/**
 * @brief Governs initialization of hardware-accelerated codecs.
 */
enum class Acceleration {
    AUTO,      ///< Prefer hardware and fall back to software when it cannot initialize.
    SOFTWARE,  ///< Use the software implementation even if hardware is available.
    REQUIRED,  ///< Return an error when hardware cannot be used.
};

/**
 * @brief Input track and decoder acceleration settings.
 */
struct VideoDecodeOptions {
    std::optional<int> track_;                             ///< Absolute input stream index.
    Acceleration       acceleration_{Acceleration::AUTO};  ///< Device negotiation policy.
    std::string        device_;  ///< FFmpeg device type, e.g. videotoolbox or vaapi.
#if XOS_AV_HAS_ASYNC
    Common::StopToken stop_;  ///< Optional cancellation for input I/O.
#endif
};

}  // namespace XOS::AV

#endif
