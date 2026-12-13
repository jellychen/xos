/**
 * @file device.cc
 * @brief Selects compiled native graphics devices without a CPU fallback.
 */

#include "../backend/device.h"
#include "../backend/unsupported-operation.h"
#if defined(XOS_XPU_METAL)
#include "../backend/metal/metal-device.h"
#endif
#if defined(XOS_XPU_D3D12)
#include "../backend/d3d12/d3d12-device.h"
#endif
#if defined(XOS_XPU_VULKAN)
#include "../backend/vulkan/vulkan-device.h"
#endif
#if defined(XOS_XPU_GLES)
#include "../backend/gles/gles-device.h"
#endif

#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Resolve one compiled API and propagate every failure from that device.
 * @param width Horizontal pixels.
 * @param height Vertical pixels.
 * @param host User selection.
 * @return Exclusive queue and target.
 * @throws std::invalid_argument On invalid size or ambiguous host handles.
 * @throws UnsupportedOperation When the requested API is unavailable.
 * @throws std::runtime_error On unavailable hardware.
 */
std::unique_ptr<Device> OpenDevice(int width, int height, const HostContext& host) {
    auto backend = host.backend_;
    if (host.IsExternal()) {
        const bool valid = backend == Backend::GLES
                               ? host.get_proc_ && !host.device_ && !host.queue_
                               : !host.get_proc_ && backend != Backend::AUTOMATIC && host.device_ &&
                                     host.queue_ &&
                                     (backend == Backend::VULKAN) == bool(host.context_);
        if (!valid) {
            throw std::invalid_argument("Incomplete or ambiguous host GPU context");
        }
    }
    if (width < 1 || height < 1 || width > 16384 || height > 16384) {
        throw std::invalid_argument("Expected extent 1..16384");
    }

    /*
     * Resolve the platform default before calling a driver. Initialization
     * errors belong to that API and must never trigger another factory.
     */
    if (backend == Backend::AUTOMATIC) {
#if defined(XOS_XPU_METAL)
        backend = Backend::METAL;
#elif defined(XOS_XPU_D3D12)
        backend = Backend::D3D12;
#elif defined(XOS_XPU_VULKAN)
        backend = Backend::VULKAN;
#elif defined(XOS_XPU_GLES) && defined(XOS_XPU_LINK_GLES)
        backend = Backend::GLES;
#else
        throw UnsupportedOperation("No GPU backend available for automatic initialization");
#endif
    }

    switch (backend) {
#if defined(XOS_XPU_METAL)
    case Backend::METAL: return MakeMetalDevice(width, height, host);
#endif
#if defined(XOS_XPU_D3D12)
    case Backend::D3D12: return MakeD3D12Device(width, height, host);
#endif
#if defined(XOS_XPU_VULKAN)
    case Backend::VULKAN: return MakeVulkanDevice(width, height, host);
#endif
#if defined(XOS_XPU_GLES)
    case Backend::GLES:
#if !defined(XOS_XPU_LINK_GLES)
        if (!host.get_proc_) {
            throw UnsupportedOperation("GLES requires a current context and function resolver");
        }
#endif
        return MakeGlesDevice(width, height, host);
#endif
    default: throw UnsupportedOperation("Requested GPU backend is not compiled");
    }
}

}
