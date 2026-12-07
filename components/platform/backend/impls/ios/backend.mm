/**
 * @file backend.mm
 * @brief Selects the native iOS application backend.
 */

#include "../../apple-mobile-backend.h"

namespace XOS::Platform {

/**
 * @brief Creates the portable system adapter for iOS.
 * @return Owning backend for the current application.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<Internal::AppleMobileBackend>(OperatingSystem::IOS, "iOS");
}

}  // namespace XOS::Platform
