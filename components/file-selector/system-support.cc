/**
 * @file system-support.cc
 * @brief Reports selection capabilities from the linked platform implementation.
 */

#include "system-support.h"

namespace XOS::FileSelector {

/**
 * @brief Classify the selected backend independently of transient session permissions.
 * @return The selection modes provided by this build without a host override.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_FILE_SELECTOR_MODAL)
    return SystemSupport::SUPPORTED;
#elif defined(XOS_FILE_SELECTOR_UIKIT)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}
