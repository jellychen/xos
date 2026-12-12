/**
 * @file device.cc
 * @brief Selects compiled native graphics devices without a CPU fallback.
 */

#include "../backend/device.h"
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
 * @brief Try available APIs in platform order only for automatic selection.
 * @param width Horizontal pixels.
 * @param height Vertical pixels.
 * @param host User selection.
 * @return Exclusive queue and target.
 * @throws std::invalid_argument On invalid size.
 * @throws std::runtime_error On unavailable hardware.
 */
std::unique_ptr<Device> OpenDevice(int width, int height, const HostContext& host) {
    const auto backend = host.backend_;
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
     * Retain the last driver diagnostic if every automatic candidate fails.
     */
    using Factory = std::unique_ptr<Device> (*)(int, int, const HostContext&);
    std::exception_ptr failure;
    for (auto api : {Backend::METAL, Backend::D3D12, Backend::VULKAN, Backend::GLES}) {
        if (backend != Backend::AUTOMATIC && backend != api) {
            continue;
        }

        /*
         * Only compiled backends participate in discovery.
         */
        Factory factory = nullptr;
        switch (api) {
#if defined(XOS_XPU_METAL)
        case Backend::METAL: factory = MakeMetalDevice; break;
#endif
#if defined(XOS_XPU_D3D12)
        case Backend::D3D12: factory = MakeD3D12Device; break;
#endif
#if defined(XOS_XPU_VULKAN)
        case Backend::VULKAN: factory = MakeVulkanDevice; break;
#endif
#if defined(XOS_XPU_GLES)
        case Backend::GLES:
#if !defined(XOS_XPU_LINK_GLES)
            if (!host.get_proc_) {
                continue;
            }
#endif
            factory = MakeGlesDevice;
            break;
#endif
        default: continue;
        }
        try {
            return factory(width, height, host);
        } catch (const std::runtime_error&) {
            failure = std::current_exception();
        }
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
    throw std::runtime_error("No compatible GPU backend or current GLES provider");
}

}
