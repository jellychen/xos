/**
 * @file unsupported.cc
 * @brief Provides explicit unsupported results on targets without a system transport.
 */

#include "native.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Creates the fallback transport for this build.
 * @return A backend that reports unsupported operations.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<Backend>();
}

}  // namespace XOS::Bluetooth::Detail
