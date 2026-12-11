/**
 * @file system-support.cc
 * @brief Reports the rendering capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Nerion {

/**
 * @brief Report the current system and build's rendering support.
 * @details Scene operations remain available when no rendering backend is compiled.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_HAS_METAL) || defined(NXR_HAS_GLES) || defined(NXR_HAS_VULKAN) || defined(NXR_HAS_D3D12)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace XOS::Nerion
