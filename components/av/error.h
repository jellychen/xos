/**
 * @file error.h
 * @brief Defines the typed failure returned by AV operations.
 */

#ifndef XOS_AV_ERROR_H
#define XOS_AV_ERROR_H

#include "common/types/result.h"

#include <string>

namespace XOS::AV {

/**
 * @brief Machine-readable cause and diagnostic for a failed AV operation.
 */
struct Error {
    /**
     * @brief Error categories intended for application control flow.
     */
    enum class Code {
        INVALID_ARGUMENT,  ///< Invalid input, timeline range, or option.
        INPUT,             ///< File could not be opened, probed, or sought.
        NO_TRACK,          ///< The requested audio or video track is missing.
        UNSUPPORTED,       ///< Backend, device, codec or container unavailable.
        DECODE,            ///< A selected stream could not be decoded.
        AUDIO_DEVICE,      ///< The playback device could not start or failed.
        ENCODE,            ///< A video or audio encoder failed.
        OUTPUT,            ///< The container could not be written or published.
        CANCELLED,         ///< The caller cancelled the operation.
        INTERNAL,          ///< A resource or background task failed.
        FILE_IO,           ///< The local media file could not be read.
        NETWORK,           ///< The remote media source could not be fetched or changed midstream.
        PARSE,             ///< The media container or track metadata could not be parsed.
        VOICE_LIMIT,       ///< All mixer voice slots are busy or being released.
    };

    Code        code_;     ///< Stable error category.
    std::string message_;  ///< Context including the backend diagnostic when available.
};

/**
 * @brief Successful payload or typed AV failure.
 */
template <class T = void>
using Result = Common::Result<T, Error>;

}  // namespace XOS::AV

#endif
