/**
 * @file system-support.cc
 * @brief Reports the audio capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Audio {

/**
 * @brief Report the current system and build's audio support.
 * @details A codec-only build still supports decoding. A stub cannot open encoded sources.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_AV_STUB) || defined(XOS_AV_SYNC_ONLY) || defined(__EMSCRIPTEN__) || \
    defined(__wasi__) || defined(__CYGWIN__)
    return SystemSupport::UNSUPPORTED;
#elif defined(XOS_AUDIO_GENERIC_BACKEND) ||                                                \
    (defined(NXR_AUDIO_BSD_BACKEND) && !defined(__FreeBSD__) && !defined(__DragonFly__) && \
     !defined(__NetBSD__) && !defined(__OpenBSD__))
    return SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(_WIN32) || defined(__APPLE__) || defined(__linux__) || defined(__ANDROID__) ||      \
    defined(__OHOS__) || defined(__FreeBSD__) || defined(__DragonFly__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)
    return SystemSupport::SUPPORTED;
#else
    /*
     * A new target needs an actual output implementation before it can advertise playback.
     */
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Audio
