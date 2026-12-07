/**
 * @file backend.mm
 * @brief Selects the native visionOS application backend.
 */

#include "../../apple-mobile-backend.h"

namespace XOS::Platform {

/**
 * @brief Creates the portable system adapter for visionOS.
 * @return Owning backend for the current application.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<Internal::AppleMobileBackend>(OperatingSystem::VISIONOS, "visionOS");
}

}  // namespace XOS::Platform
