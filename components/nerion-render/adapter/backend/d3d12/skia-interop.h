/**
 * @file skia-interop.h
 * @brief Adapts D3D12 GPU sharing to the Ganesh API supplied by the Skia SDK.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SKIA_INTEROP_H
#define NXR_RENDER_ADAPTER_D3D12_SKIA_INTEROP_H

#include "graphics.h"

#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"

#if __has_include("include/gpu/ganesh/d3d/GrD3DBackendSurface.h")
#include "include/gpu/ganesh/d3d/GrD3DBackendSurface.h"
#endif
#if __has_include("include/gpu/ganesh/d3d/GrD3DDirectContext.h")
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#endif

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Create Ganesh on the host's existing Direct3D graphics queue.
 * @param backend Device, adapter and direct queue retained by the caller.
 * @return Owned Skia context, or empty if the backend cannot initialize.
 */
[[nodiscard]] inline sk_sp<GrDirectContext> MakeSkiaContext(const GrD3DBackendContext& backend) {
    /*
     * Skia moved context creation out of GrDirectContext independently of its surface API.
     */
#if __has_include("include/gpu/ganesh/d3d/GrD3DDirectContext.h")
    return GrDirectContexts::MakeD3D(backend);
#else
    return GrDirectContext::MakeDirect3D(backend);
#endif
}

/**
 * @brief Make a render-target descriptor for an existing color attachment on the same GPU.
 * @param width Texture width in physical pixels.
 * @param height Texture height in physical pixels.
 * @param resource Native attachment and its current D3D12 resource state.
 * @return Ganesh descriptor retaining the supplied attachment.
 */
[[nodiscard]] inline GrBackendRenderTarget
MakeSkiaRenderTarget(int width, int height, const GrD3DTextureResourceInfo& resource) {
    /*
     * Select the surface API independently so SDKs between the two migrations also work.
     */
#if __has_include("include/gpu/ganesh/d3d/GrD3DBackendSurface.h")
    return GrBackendRenderTargets::MakeD3D(width, height, resource);
#else
    return GrBackendRenderTarget(width, height, resource);
#endif
}

/**
 * @brief Read the current tracked state of a Skia texture for external D3D12 rendering.
 * @param texture Borrowed backend texture exported by Ganesh.
 * @return A snapshot retaining the resource, with an empty resource for other backends.
 */
[[nodiscard]] inline GrD3DTextureResourceInfo GetSkiaTextureInfo(const GrBackendTexture& texture) {
    /*
     * The namespaced API expects a valid Direct3D texture, even though the older API
     * reports incompatible backends as a normal failure.
     */
    if (!texture.isValid() || texture.backend() != GrBackendApi::kDirect3D) {
        return {};
    }
#if __has_include("include/gpu/ganesh/d3d/GrD3DBackendSurface.h")
    return GrBackendTextures::GetD3DTextureResourceInfo(texture);
#else
    /*
     * The legacy getter fills its output only for a valid Direct3D texture.
     */
    GrD3DTextureResourceInfo resource;
    return texture.getD3DTextureResourceInfo(&resource) ? resource : GrD3DTextureResourceInfo{};
#endif
}

}  // namespace XOS::Nerion::Detail::D3D

#endif
