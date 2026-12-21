/**
 * @file device.cc
 * @brief Selects the requested or default graphics device for the build.
 */

#include "device.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve Auto to the platform build default and report explicitly unavailable backends.
 * @param options Options controlling the requested operation.
 * @return The owned graphics backend device, or null if initialization failed.
 */
std::unique_ptr<Device> MakeDevice(const IsolatedOptions& options, const Surface* surface) {
    // Requested backend, resolved to the build-specific default for Auto.
    auto backend = options.backend_;
    if (options.host_.backend_ != Backend::AUTOMATIC) {
        /*
         * Resolve automatic selection to the stream actually supplied by the host.
         */
        if (backend != Backend::AUTOMATIC && backend != options.host_.backend_) {
            throw std::invalid_argument("Requested rendering backend does not match host graphics");
        }
        backend = options.host_.backend_;
    }
    if (backend == Backend::AUTOMATIC) {
#if defined(NXR_RENDER_HAS_METAL)
        backend = Backend::METAL;
#elif defined(NXR_RENDER_HAS_GLES)
        backend = Backend::GLES;
#elif defined(NXR_RENDER_HAS_VULKAN)
        backend = Backend::VULKAN;
#elif defined(NXR_RENDER_HAS_D3D12)
        backend = Backend::D3D12;
#endif
    }
    switch (backend) {
    case Backend::METAL:
#if defined(NXR_RENDER_HAS_METAL)
        return MakeMetalDevice(options);
#else
        throw std::runtime_error("The Metal backend is not available in this build");
#endif
    case Backend::GLES:
#if defined(NXR_RENDER_HAS_GLES)
        return MakeGlesDevice(options, surface);
#else
        throw std::runtime_error("The GLES backend is not available in this build");
#endif
    case Backend::VULKAN:
#if defined(NXR_RENDER_HAS_VULKAN)
        return MakeVulkanDevice(options);
#else
        throw std::runtime_error("The Vulkan backend is not available in this build");
#endif
    case Backend::D3D12:
#if defined(NXR_RENDER_HAS_D3D12)
        return MakeD3D12Device(options);
#else
        throw std::runtime_error("The Windows D3D12 backend is not available in this build");
#endif
    case Backend::AUTOMATIC: throw std::runtime_error("This build has no rendering backend");
    }
    throw std::invalid_argument("Unknown rendering backend");
}

}  // namespace XOS::Nerion::Detail
