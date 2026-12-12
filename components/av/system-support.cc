/**
 * @file system-support.cc
 * @brief Combines the independently compiled video and audio backends.
 */

#include "system-support.h"

namespace XOS::AV {

/**
 * @brief Check support for video playback with native audio output.
 * @return The usable subset of the linked AV implementation.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    const auto video = Video::IsCurrentSystemSupported();
    if (video == SystemSupport::UNSUPPORTED) {
        return video;
    }
    return Audio::IsCurrentSystemSupported() == SystemSupport::SUPPORTED
               ? video
               : SystemSupport::PARTIALLY_SUPPORTED;
}

}  // namespace XOS::AV
