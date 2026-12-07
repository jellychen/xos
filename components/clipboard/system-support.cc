/**
 * @file system-support.cc
 * @brief Reports which clipboard and drag backends are present in the build.
 */

#include "system-support.h"
#include "backend/native.h"

namespace XOS::Clipboard {

/**
 * @brief Classify the system integration without touching the clipboard.
 * @return The capability level of the selected backend.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    if (Detail::HasHost()) {
        return SystemSupport::PARTIALLY_SUPPORTED;
    }
#if defined(XOS_CLIPBOARD_DRAG)
    return SystemSupport::SUPPORTED;
#elif defined(XOS_CLIPBOARD_HARMONY)
    return Detail::HasHarmonyBackend() ? SystemSupport::PARTIALLY_SUPPORTED
                                       : SystemSupport::UNSUPPORTED;
#elif defined(XOS_CLIPBOARD_SYSTEM)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Clipboard
