/**
 * @file status.cc
 * @brief Supplies the fallback status adapter for unsupported platforms.
 */

#include "../../status-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{.network_interfaces_ = NativeNetworkInterfaceReader()};
    return adapter;
}

}  // namespace XOS::Platform::Internal
