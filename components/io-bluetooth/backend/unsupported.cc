/**
 * @file unsupported.cc
 * @brief Provides explicit unsupported results on targets without a system transport.
 */

#include "native.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Creates the fallback transport for this build.
 * @return No transport, so the session skips allocation of both worker queues.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return nullptr;
}

}  // namespace XOS::Bluetooth::Detail
