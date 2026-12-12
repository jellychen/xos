/**
 * @file nerion-support.cc
 * @brief Exercise the installed support API without creating a native window or graphics device.
 */

#include <nerion/system-support.h>

namespace {

using namespace XOS::Nerion;
using XOS::SystemSupport;

/**
 * @brief Ensure automatic selection is exactly the union of the explicitly packaged APIs.
 * @return Zero on success or a diagnostic exit code identifying the failed contract.
 */
int VerifySupport() {
    static_assert(noexcept(IsCurrentSystemSupported()));
    static_assert(noexcept(GetRenderSupport()));
    static_assert(noexcept(GetSurfaceSupport(SurfaceKind::WIN32_WINDOW)));
    static_assert(noexcept(GetTraceSupport()));

    // The tracer is packaged independently from raster support, including on CPU-only hosts.
    if (GetTraceSupport(static_cast<TraceBackend>(99)) != SystemSupport::UNSUPPORTED ||
        GetTraceSupport() != GetTraceSupport(TraceBackend::CPU)) {
        return 30;
    }
#if defined(NXR_EXPECT_TRACE)
    constexpr TraceBackend kTracers[]{
        TraceBackend::CPU,
        TraceBackend::METAL_COMPUTE,
        TraceBackend::METAL_RAY_TRACING,
        TraceBackend::VULKAN_COMPUTE,
        TraceBackend::VULKAN_RAY_TRACING,
        TraceBackend::CUDA,
        TraceBackend::DIRECTX_COMPUTE,
        TraceBackend::WEBGPU_COMPUTE};
    constexpr unsigned kTraceMask = NXR_EXPECT_TRACE;
    unsigned traceBit = 1;
    for (const auto backend : kTracers) {
        const auto expected =
            (kTraceMask & traceBit) ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
        if (GetTraceSupport(backend) != expected) {
            return 31;
        }
        traceBit <<= 1;
    }
#endif

    /*
     * No SDK-specific types are needed, including on targets without a C++ runtime.
     */
    constexpr Backend kApis[]{Backend::METAL, Backend::GLES, Backend::VULKAN, Backend::D3D12};
    constexpr RenderUse kUses[]{
        RenderUse::HEADLESS,      RenderUse::HOST_TEXTURE, RenderUse::NATIVE_WINDOW,
        RenderUse::DESKTOP_WINDOW, RenderUse::UI_VIEW,      RenderUse::SKIA_VIEW};
    constexpr SurfaceKind kKinds[]{
        SurfaceKind::APPLE_LAYER, SurfaceKind::APPLE_EAGL_LAYER, SurfaceKind::WIN32_WINDOW,
        SurfaceKind::X11_WINDOW,  SurfaceKind::WAYLAND_SURFACE, SurfaceKind::ANDROID_WINDOW,
        SurfaceKind::OHOS_WINDOW};

#if defined(NXR_EXPECT_PATHS)
    /*
     * The cross-target test supplies one independent backend mask per use and native handle.
     * An implementation returning UNSUPPORTED unconditionally must fail on a GPU build.
     */
    constexpr unsigned kExpected[]{NXR_EXPECT_PATHS};
    static_assert(sizeof(kExpected) == sizeof(unsigned) * (6 + 7));
    unsigned index = 0;
    for (const auto use : kUses) {
        unsigned bit = 1;
        for (const auto api : kApis) {
            if ((GetRenderSupport(api, use) == SystemSupport::SUPPORTED) !=
                ((kExpected[index] & bit) != 0)) {
                return 10 + index;
            }
            bit <<= 1;
        }
        ++index;
    }
    for (const auto kind : kKinds) {
        unsigned bit = 1;
        for (const auto api : kApis) {
            if ((GetSurfaceSupport(kind, api) == SystemSupport::SUPPORTED) !=
                ((kExpected[index] & bit) != 0)) {
                return 10 + index;
            }
            bit <<= 1;
        }
        ++index;
    }
#endif
    if (GetRenderSupport() != IsCurrentSystemSupported() ||
        GetRenderSupport(static_cast<Backend>(99)) != SystemSupport::UNSUPPORTED ||
        GetRenderSupport(Backend::AUTOMATIC, static_cast<RenderUse>(99)) != SystemSupport::UNSUPPORTED ||
        GetSurfaceSupport(static_cast<SurfaceKind>(99)) != SystemSupport::UNSUPPORTED) {
        return 1;
    }

    /*
     * Optional integrations cannot enable an API excluded from the library.
     */
    for (const auto use : kUses) {
        bool any = false;
        for (const auto api : kApis) {
            const auto support = GetRenderSupport(api, use);
            if (support == SystemSupport::SUPPORTED) {
                if (GetRenderSupport(api) != SystemSupport::SUPPORTED) {
                    return 2;
                }
                any = true;
            } else if (support != SystemSupport::UNSUPPORTED) {
                return 3;
            }
        }
        if (any != (GetRenderSupport(Backend::AUTOMATIC, use) == SystemSupport::SUPPORTED)) {
            return 4;
        }
    }

    /*
     * Every advertised native output must accept at least one concrete surface kind.
     */
    for (const auto api : kApis) {
        bool native = false;
        for (const auto kind : kKinds) {
            if (GetSurfaceSupport(kind, api) == SystemSupport::SUPPORTED) {
                if (GetSurfaceSupport(kind) != SystemSupport::SUPPORTED) {
                    return 5;
                }
                native = true;
            }
        }
        if (native != (GetRenderSupport(api, RenderUse::NATIVE_WINDOW) == SystemSupport::SUPPORTED)) {
            return 6;
        }
    }
    for (const auto kind : kKinds) {
        bool any = false;
        for (const auto api : kApis) {
            any |= GetSurfaceSupport(kind, api) == SystemSupport::SUPPORTED;
        }
        if (any != (GetSurfaceSupport(kind) == SystemSupport::SUPPORTED)) {
            return 8;
        }
    }
#if defined(NXR_EXPECT_NO_RASTER)
    if (IsCurrentSystemSupported() != SystemSupport::UNSUPPORTED) {
        return 7;
    }
#endif
    return 0;
}

}  // namespace

/**
 * @brief Run the portable consumer test without relying on assertions in release builds.
 * @return The first failed support contract, or zero.
 */
int main() {
    return VerifySupport();
}
