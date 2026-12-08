/**
 * @file system-support.cc
 * @brief Reports the capabilities of the backend selected at build time.
 */

#include "system-support.h"

namespace XOS::Bluetooth {

/**
 * @brief Returns this build's native Bluetooth support level.
 * @return Component support level without probing hardware or permissions.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_BLUETOOTH_HAS_NATIVE_BACKEND)
    return XOS::SystemSupport::SUPPORTED;
#elif defined(XOS_BLUETOOTH_HAS_PARTIAL_BACKEND) || \
    (defined(XOS_BLUETOOTH_TRY_HARMONY_STATUS) &&   \
     __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>))
    return XOS::SystemSupport::PARTIALLY_SUPPORTED;
#else
    return XOS::SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Bluetooth
