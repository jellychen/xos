/**
 * @file system-support.cc
 * @brief Resolve the packaged raster APIs and native presentation adapters without a GPU.
 */

#include "system-support.h"

namespace XOS::Nerion {
namespace {

/**
 * @brief Internal backend bits independent of the public enumerator values.
 */
constexpr unsigned kMetal = 1u, kGles = 2u, kVulkan = 4u, kD3d12 = 8u;

/**
 * @brief Limit a query to one graphics API without shifting an unchecked enum value.
 * @param backend Public backend requested by the application.
 * @return Zero for invalid values, all known bits for automatic selection.
 */
constexpr unsigned Candidates(Backend backend) noexcept {
    switch (backend) {
    case Backend::AUTOMATIC: return kMetal | kGles | kVulkan | kD3d12;
    case Backend::METAL:     return kMetal;
    case Backend::GLES:      return kGles;
    case Backend::VULKAN:    return kVulkan;
    case Backend::D3D12:     return kD3d12;
    }
    return 0;
}

/**
 * @brief Combine only the raster implementations linked into the current library.
 * @return Zero for CPU-only targets, including the capability-only distribution.
 */
constexpr unsigned CompiledBackends() noexcept {
    unsigned mask = 0;
#if defined(NXR_RENDER_HAS_METAL) && defined(NXR_RENDER_HAS_APPLE_LAYER)
    mask |= kMetal;
#endif
#if defined(NXR_RENDER_HAS_GLES)
    mask |= kGles;
#endif
#if defined(NXR_RENDER_HAS_VULKAN)
    mask |= kVulkan;
#endif
#if defined(NXR_RENDER_HAS_D3D12) && defined(_WIN32) && !defined(__CYGWIN__)
    mask |= kD3d12;
#endif
    return mask;
}

/**
 * @brief Map a native handle to its presentation adapters before filtering by the build.
 * @param kind Native handle category supplied by the caller.
 * @return Bit mask of APIs accepting this window ABI, or zero on an incompatible target.
 */
constexpr unsigned WindowBackends(SurfaceKind kind) noexcept {
    switch (kind) {
#if defined(NXR_RENDER_HAS_APPLE_LAYER)
    case SurfaceKind::APPLE_LAYER:
#if defined(NXR_RENDER_GLES_EAGL)
        return kMetal | kVulkan;
    case SurfaceKind::APPLE_EAGL_LAYER: return kGles;
#else
        return kMetal | kVulkan | kGles;
#endif
#elif defined(NXR_RENDER_PLATFORM_OHOS)
    case SurfaceKind::OHOS_WINDOW: return kGles | kVulkan;
#elif defined(__ANDROID__)
    case SurfaceKind::ANDROID_WINDOW: return kGles | kVulkan;
#elif defined(_WIN32) && !defined(__CYGWIN__)
    case SurfaceKind::WIN32_WINDOW: return kD3d12 | kGles | kVulkan;
#elif defined(NXR_RENDER_DESKTOP_GLES_WSI) || defined(NXR_RENDER_DESKTOP_VULKAN_WSI)
    case SurfaceKind::X11_WINDOW:
    case SurfaceKind::WAYLAND_SURFACE: {
        unsigned mask = 0;
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
        mask |= kGles;
#endif
#if defined(NXR_RENDER_DESKTOP_VULKAN_WSI)
        mask |= kVulkan;
#endif
        return mask;
    }
#endif
    default: return 0;
    }
}

/**
 * @brief Collect all native window families served by this particular library.
 * @return No presentation bits when only host or offscreen rendering was packaged.
 */
constexpr unsigned NativeBackends() noexcept {
    return WindowBackends(SurfaceKind::APPLE_LAYER) |
           WindowBackends(SurfaceKind::APPLE_EAGL_LAYER) |
           WindowBackends(SurfaceKind::ANDROID_WINDOW) | WindowBackends(SurfaceKind::OHOS_WINDOW) |
           WindowBackends(SurfaceKind::WIN32_WINDOW) | WindowBackends(SurfaceKind::X11_WINDOW) |
           WindowBackends(SurfaceKind::WAYLAND_SURFACE);
}

/**
 * @brief Limit optional integrations to the adapters built alongside Nerion.
 * @param use Output or embedding mode required by the application.
 * @return Candidate APIs for the requested path, before intersecting the packaged backends.
 */
constexpr unsigned Integrations(RenderUse use) noexcept {
    switch (use) {
    case RenderUse::HEADLESS:
    case RenderUse::HOST_TEXTURE:  return CompiledBackends();
    case RenderUse::NATIVE_WINDOW: return NativeBackends();
    case RenderUse::DESKTOP_WINDOW:
#if defined(NXR_RENDER_HAS_DESKTOP_WINDOW)
        return NativeBackends();
#else
        return 0;
#endif
    case RenderUse::UI_VIEW: {
        unsigned mask = 0;
#if defined(NXR_RENDER_UI_HOST_METAL)
        mask |= kMetal;
#endif
#if defined(NXR_RENDER_UI_HOST_GLES)
        mask |= kGles;
#endif
#if defined(NXR_RENDER_UI_HOST_VULKAN)
        mask |= kVulkan;
#endif
#if defined(NXR_RENDER_UI_HOST_D3D12)
        mask |= kD3d12;
#endif
        return mask;
    }
    case RenderUse::SKIA_VIEW:
#if defined(NXR_RENDER_HAS_SKIA) && defined(NXR_RENDER_HAS_D3D12_SKIA)
        return CompiledBackends();
#elif defined(NXR_RENDER_HAS_SKIA)
        return kMetal | kGles | kVulkan;
#else
        return 0;
#endif
    }
    return 0;
}

}  // namespace

/**
 * @brief Resolve the primary real-time rendering operation.
 * @return Support for at least one packaged raster backend.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return GetRenderSupport();
}

/**
 * @brief Intersect an API request with compiled implementations and the integration layer.
 * @param backend Explicit API or automatic selection.
 * @param use Output or embedding mode.
 * @return UNSUPPORTED when the intersection is empty.
 */
SystemSupport GetRenderSupport(Backend backend, RenderUse use) noexcept {
    return (Candidates(backend) & CompiledBackends() & Integrations(use)) != 0
               ? SystemSupport::SUPPORTED
               : SystemSupport::UNSUPPORTED;
}

/**
 * @brief Reject window types that would require casting between incompatible native handles.
 * @param kind Native presentation ABI.
 * @param backend Explicit API or automatic selection.
 * @return Whether the library contains a matching presentation implementation.
 */
SystemSupport GetSurfaceSupport(SurfaceKind kind, Backend backend) noexcept {
    return (Candidates(backend) & CompiledBackends() & WindowBackends(kind)) != 0
               ? SystemSupport::SUPPORTED
               : SystemSupport::UNSUPPORTED;
}

#if defined(NXR_RENDER_DISABLE_PATH_TRACING)
/**
 * @brief Keep the device-free support query linkable when the tracer is excluded.
 * @param backend Any path tracing device requested by an application.
 * @return Unsupported for every device, including automatic selection.
 */
SystemSupport GetTraceSupport([[maybe_unused]] TraceBackend backend) noexcept {
    return SystemSupport::UNSUPPORTED;
}
#endif

}  // namespace XOS::Nerion
