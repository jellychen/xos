/**
 * @file system-support.cc
 * @brief Reports the audio capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Audio {

/**
 * @brief Report the current system and build's audio support.
 * @details Audio decoding and mixing remain available on builds without a native output backend.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_AUDIO_GENERIC_BACKEND) ||                                                  \
    (defined(NXR_AUDIO_BSD_BACKEND) && !defined(__FreeBSD__) && !defined(__DragonFly__) && \
     !defined(__NetBSD__) && !defined(__OpenBSD__))
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Audio
