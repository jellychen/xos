/**
 * @file system-support.cc
 * @brief Reports the event bus capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Subscriber {

/**
 * @brief Report the current system and build's event bus support.
 * @details The event bus runs with or without C++ exception support.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Subscriber
