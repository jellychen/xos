/**
 * @file system-support.cc
 * @brief Reports the video capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Video {

/**
 * @brief Report the current system and build's video support.
 * @details Codec and audio device availability is checked when opening media.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_AV_STUB)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Video
