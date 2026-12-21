/**
 * @file trace-support.cc
 * @brief Report only the path tracing implementations linked into this package.
 */

#include "trace-support.h"

namespace XOS::Nerion {

/**
 * @brief Resolve build support independently of the raster and window-system backends.
 * @param backend Requested trace implementation.
 * @return A device-free support result, including on targets without an integrator.
 */
XOS::SystemSupport GetTraceSupport(TraceBackend backend) noexcept {
    switch (backend) {
    case TraceBackend::AUTO:
    case TraceBackend::CPU:
#if defined(NXR_RENDER_TRACER_HAS_METAL)
    case TraceBackend::METAL_COMPUTE:
    case TraceBackend::METAL_RAY_TRACING:
#endif
#if defined(NXR_RENDER_TRACER_HAS_VULKAN)
    case TraceBackend::VULKAN_COMPUTE:
    case TraceBackend::VULKAN_RAY_TRACING:
#endif
#if defined(NXR_RENDER_TRACER_HAS_CUDA)
    case TraceBackend::CUDA:
#endif
#if defined(NXR_RENDER_TRACER_HAS_DIRECTX)
    case TraceBackend::DIRECTX_COMPUTE:
#endif
#if defined(NXR_RENDER_TRACER_HAS_D3D12)
    case TraceBackend::D3D12_COMPUTE:
#if __has_include(<dxcapi.h>)
    case TraceBackend::D3D12_RAY_TRACING:
#endif
#endif
#if defined(NXR_RENDER_TRACER_HAS_WEBGPU) && \
    (defined(NXR_RENDER_TRACER_HAS_DAWN) ||  \
     (defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)))
    case TraceBackend::WEBGPU_COMPUTE:
#endif
        return SystemSupport::SUPPORTED;
    default: return SystemSupport::UNSUPPORTED;
    }
}

}  // namespace XOS::Nerion
